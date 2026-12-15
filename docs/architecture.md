# Architecture

This document describes how the project is put together: the layers, the two binaries, how
an application gets onto the board, and how it is tested. The reasons behind the shape are in
[coding-rule.md](coding-rule.md): the structure is what remains when every function does one
job.

## The pieces

Two programs run on the chip, and one runs on the host:

| Program | Where | What it does |
|---|---|---|
| **bootloader** | flash `0x08000000`, 64 KB | starts the application, or takes a new one over UART |
| **firmware** | flash `0x08010000`, 448 KB | reads an MPU6050, moves a servo, streams the readings |
| **app** (Rust CLI) | the PC or a Raspberry Pi | uploads an image to the bootloader |

The board is an STM32F446RE Nucleo-64. The UART is USART2, which the ST-Link forwards as a
virtual COM port (`/dev/ttyACM0`), so the upload tool needs only a USB cable.

## Layers

```
        main.c (firmware)              bootloader/main.c
              |                               |
        +-----+------+                 +------+--------+
        |    app     |                 | handlers      |
        +-----+------+                 | protocol      |
              |                        | serial_transport
              |                        +------+--------+
              +---------- serial -------------+
              |
            board  (wiring: pins, clocks, which peripheral)
              |
           drivers (rcc gpio uart dma dma_ring uart_dma adc adc_dma timer_trigger i2c pwm systick flash fault mpu6050 servo)
              |
           regs / CMSIS headers

   common/ (ring buffer, string and byte helpers) is used by every layer
```

Each layer talks only to the one below it.

- **drivers** know one peripheral of the chip and nothing about the board. A driver takes the
  register block as an argument (`uart_init(&out, USART2, ...)`), so a test can hand it a
  fake one. `mpu6050` and `servo` are drivers of a device, built on `i2c` and `pwm`.
- **board** is the wiring: which pin, which alternate function, which clock, which peripheral
  instance. It is split into one `.c` and one header per feature (`board_usart2`,
  `board_i2c1`, `board_pwm`, ...) so a binary links only what it starts. The bootloader
  never links the I2C or PWM wiring. Board owns no peripheral state: the caller passes in the
  handle to fill. The one thing it remembers is a claim flag for each peripheral with a fixed
  role (USART2, I2C1, TIM2, ADC1, ADC2) and for each DMA1 and DMA2 stream, so a second init answers
  `BOARD_ERR_TAKEN` and cannot create a second handle on the same registers. A stream belongs to
  whoever takes it first, which is how two peripherals are stopped from sharing one.
- **serial** is a byte stream on top of one `Uart_t`: a receive ring, a transmit ring, the
  error counters and the interrupt service routine. It knows no registers (that is `uart`),
  no pins (that is `board`) and no meaning of the bytes (that is the protocol).
- **app** is the behaviour of the firmware (`app`, and `adc_monitor` for the analog side, `mic`, `mic_level` and `mic_report` for the microphone). It takes the handles as parameters and never
  includes a `board_*.h`.
- **bootloader** modules (`protocol`, `handlers`, `serial_transport`, `app_flash`) work in
  the same way: they get what they need as arguments.
- **main.c** (one for each binary) is the composition root. It calls board, passes the
  handles into the layers above, and defines the interrupt handler as one line
  (`serial_irq(&serial2)`). It also holds the only global variables and the fail codes.

The result is that every layer can be tested without the ones above it, and often without
the ones below it too.

## Memory map

```
0x08000000  +----------------------+
            | bootloader  (64 KB)  |   flash sectors 0..3
0x08010000  +----------------------+
            | vector table         |   application, flash sectors 4..7
            | ...                  |   (64 KB + 3 x 128 KB = 448 KB)
0x08010200  | image header (32 B)  |
            | code and data        |
0x08080000  +----------------------+   end of the 512 KB flash

0x20000000  RAM, 128 KB, used by whichever program is running
```

Both programs have their own linker script (`bootloader/bootloader.ld`, `f446.ld`). The
application's script puts the vector table first, pads to `0x200`, and places the image
header there (and asserts that it landed in the right place).

The bootloader never erases or writes sectors 0..3. This is enforced in one place:
`bootloader/app_flash.c` is the only file that knows where the application region is, and
it works on a `Flash_Region_t` that the flash driver checks on every call. An offset coming
from the wire is relative to the start of the region, so no offset can reach the
bootloader's own sectors.

## The image header

The firmware starts with a 32-byte header at offset `0x200`:

| Offset | Field | Meaning |
|---|---|---|
| 0 | `magic` | `0xB007AB1E` |
| 4 | `header_ver` | format of the header, now 1 |
| 8 | `size` | image size in bytes, filled in by the linker |
| 12 | `crc32` | zlib CRC-32 of the image, with this field read as zero |
| 16 | `app_version` | version of the application |
| 20 | reserved | 12 bytes |

The CRC cannot be known before linking, so `tools/patch_image.py` runs after the link. It
computes the CRC, patches it into the ELF (so a debugger `load` flashes a valid image) and
writes `firmware.bin` from the patched ELF, so the two cannot disagree.

`boot/` validates an image: magic, header version, a size that fits the region and is a
multiple of 4, a stack pointer inside RAM and 8-byte aligned, a Thumb reset vector that points
inside the image (after the header), and last the CRC. The same code runs on the board and in the
host tests.

## Boot flow

```
reset
  |
  v
bootloader main: read the clock, start systick, USART2, serial, the button
  |
  +-- USER button held? ---- no ----> image_get_entry (header and vector table valid?)
  |                                       |
  |                                       +-- yes --> flush the UART, reset it, jump to the app
  |                                       |
  |                                       +-- no  --> stay in the bootloader
  yes
  |
  v
upload mode: init flash, transport, handlers, protocol; then poll forever
```

The bootloader keeps the clock the chip starts with and does not configure the 180 MHz PLL.
Before it jumps to the application, the `before_boot` hook (`{fn, ctx}` in `Bootloader_Ctx`)
waits for the transmit ring to empty, turns the UART interrupt off and resets the UART, so
the application starts with a quiet peripheral. Application and bootloader share nothing at
runtime.

The application then takes over: `board_clock_init` starts the 180 MHz clock and systick.

If a setup step fails, the program calls `board_fail(code)`, which blinks the code on the LED
and never returns. The codes are listed in each `main.c`.

## The upload protocol

Request:

```
A5 | cmd | len (u16, little-endian) | payload (len bytes) | crc32 (u32, little-endian)
```

Reply: the same frame, with `cmd | 0x80`, and a payload that starts with a status byte. The
CRC is zlib's CRC-32 over everything except the start byte. The payload is at most 512 bytes.
The host sends one frame and waits for the reply before sending the next.

| Command | Value | Payload | What the bootloader does |
|---|---|---|---|
| HELLO | 1 | none | answers the protocol version and the largest payload |
| ERASE | 2 | none | erases the application region |
| WRITE | 3 | u32 offset + data | programs the data at an offset inside the region (word-aligned) |
| VALIDATE | 4 | none | validates the image in flash (the CLI calls it `finish`) |
| BOOT | 5 | none | starts the application |

Reply status: 0 OK, 1 BadCrc, 2 BadLength, 3 BadCommand, 4 HandlerFailed, 5 NotReady.

The bootloader remembers one thing about the image:

```
UNVERIFIED --validate ok--> VERIFIED --boot--> BOOT_PENDING --> (jump)
     ^                          |
     +-- erase, write, failed validate
```

BOOT answers NotReady unless the image has been validated since the last change. When BOOT
is accepted, the reply is queued, and the next `protocol_poll` first sends it out and then
calls the boot handler, so the host always gets its answer before the chip leaves.

A frame that stalls for more than 500 ms is dropped, and the transport is reset.

## Inside the bootloader

```
serial_transport    adapts a Serial_t to the Transport_t interface (read, write, reset)
protocol            frames, checks the CRC, dispatches a command, queues the reply,
                    keeps the image state. Works on a Transport_t and a Protocol_Handlers.
handlers            the four operations (erase, write, validate, boot) behind the
                    function table Protocol_Handlers {ctx, erase_app, write_app, ...}
app_flash           the flash policy: the application region and nothing else
flash driver        sectors, programming, verify; works on a Flash_Region_t
```

`protocol` knows nothing about the UART or about flash. It gets a `Transport_t` (a table of
functions and a context) and a `Protocol_Handlers` (the same). That is why the host tests
can run the real `protocol.c` against a fake transport, and why `tests/sim/proto_sim.c` can run
it behind a pseudo-terminal with a RAM flash. The CLI test runs the real Rust tool against
that.

## Inside the firmware

Start-up is `startup.c` (the vector table, whole: one slot per interrupt line of the chip, placed by
the IRQ number of the CMSIS header and checked by `tools/check_vector_table.py`; `Reset_Handler`;
weak default handlers) and then `main`:

1. `board_clock_init`, `board_led_init`, `board_mco1_enable`
2. `board_usart2_init`, `serial_init` with two 256-byte rings
3. `board_i2c1_init`, `board_pwm_init`
4. `app_init`: the MPU6050, the servo, and the servo to its start angle
5. the loop: `app_step(&app, systick_get_ticks())`; the LED toggles when it echoed a byte

`app_step` is non-blocking. Every 50 ms it reads the accelerometer, moves the servo when the
tilt changed by 3 degrees or more, and queues a line `ax=... ay=... az=...` on the serial
transmit ring. It also echoes one received byte per step.

Data flow on the UART:

```
USART2 interrupt --> serial_irq --> rx ring --> serial_read  --> app_step
app_step --> serial_write --> tx ring --> TXE interrupt --> USART2 --> ST-Link --> PC
```

The interrupt handler only moves bytes and counts errors (dropped, overrun, framing, noise,
parity). A full ring drops the byte and counts it; nothing blocks. The race between
`serial_write` and the transmit interrupt (clearing TXEIE while a byte slips into the ring)
is handled in the interrupt and has a test that fails without the fix.

A fault handler (`drivers/fault`) reads the fault registers and reports the cause.

## The host tool

`tools/app` is a Rust workspace. Its layers match the device's:

1. **Transport** moves bytes (`Transport`; the serial port).
2. **Framing** delimits and checks them (`Framer`: `encode`, `read_frame`, `decode`). It
   differs per link, so another link would get another framer.
3. **Messages** are commands and replies. An `Op` per command decides what to do with a
   result and what advice to print.

`tools/upload.py` is a short Python version of the same protocol, and `tools/patch_image.py`
is the post-link step. See `tools/app/README.md`.

## Errors

Fallible functions return a status or a result struct:
`{status, operation, source, code, line}`. A layer reports its own status and puts the code
of the layer below into `code`, so the origin of a failure is not lost. `source` is left 0
until the logging layer exists. Details are in [coding-style.md](coding-style.md).

## Tests

All host tests are in `tests/` and run with CTest (see `TESTING.md`).

- **Drivers** run on a fake register block (a plain `USART_TypeDef` in RAM). Tests set
  status bits and read the registers back.
- **Layers above drivers** replace the layer below with the linker's `--wrap`, and record
  the calls. `test_board.c` and `test_app.c` work like this: board is tested for which pin
  and which clock it asks for, the app for what it does with the values it gets.
- **Flash** runs the real driver on a fake 512 KB chip.
- **The protocol** is tested directly (`test_protocol.c`, `test_handlers.c`) and end to end
  through `proto_sim`, a program that links the real `protocol.c` and image validation to a
  pseudo-terminal. The Rust CLI test and the Python upload test talk to it.
- The Rust crates have their own unit tests (`cargo test --workspace`).

What the host cannot show (that PA2 really is the ST-Link's transmit line, timing,
interrupt behaviour) is checked on the board. The README says which parts have been.

## What is not built yet

- the logging layer (the `source` field of the results, and `logger/`)
- result structs for the drivers other than flash, uart and serial
- DMA transfers for the UART, an ADC driver, an RTOS
- CI
