# STM32F446RE: bare-metal C23 firmware, bootloader and host tool

A portfolio project for the STM32F446RE (Nucleo-64), written without HAL or
vendor libraries: only the CMSIS register headers are used. It contains:

- a **bootloader** that receives a firmware image over UART, checks it (CRC-32, header,
  vector table) and starts it
- an **application** that reads an MPU6050 over I2C, moves a servo with PWM and streams
  the readings over the ST-Link virtual COM port
- a **Rust command-line tool** (`tools/app`) that uploads images to the bootloader
- **host unit tests** for almost everything, so most of the code is checked without a board

The code is C23 (`nullptr`, `constexpr`, `[[nodiscard]]`, typed enums), built freestanding
with `arm-none-eabi-gcc`.

> This is a showcase. Some parts are built with more structure than the task needs, to show
> the patterns (result structs, typestate builders, layered libraries). A shorter solution
> exists for many of them.

## Hardware

- ST Nucleo-F446RE (STM32F446RE, Cortex-M4, 180 MHz from the 8 MHz ST-Link clock)
- MPU6050 on I2C1 (PB8 SCL, PB9 SDA), a servo on TIM2 channel 1 (PA0)
- USART2 on PA2/PA3, which the ST-Link forwards as `/dev/ttyACM0`
- A potentiometer on PA1 (Arduino A1) for ADC1 channel 1
- LED on PA5, USER button on PC13

## Memory map

| Region | Address | Size | Content |
|---|---|---|---|
| Bootloader | `0x08000000` | 64 KB (sectors 0..3) | `bootloader/` |
| Application | `0x08010000` | 448 KB (sectors 4..7) | vector table, image header at `+0x200`, code |

The image header holds a magic number, size, CRC-32 and version. `tools/patch_image.py`
fills in the size and CRC after the link, and writes `firmware.bin`. The bootloader never
erases or writes sectors 0..3.

## Layout

```
drivers/     chip-level drivers: rcc, gpio, uart, i2c, pwm, systick, flash, fault,
             and the sensor/servo drivers mpu6050 and servo
board/       wiring for this board: which pin, which clock, which peripheral instance
serial/      a byte stream on top of uart: ring buffers, interrupt logic, counters
app/         the firmware's behaviour; takes handles as parameters, never includes board
boot/        image header: validation, entry point, flash layout
bootloader/  the bootloader: protocol, handlers, flash writer, transport
common/      ring buffer, string and assert helpers
logger/      reserved for the logging layer (empty for now)
tools/       app (Rust upload tool), upload.py, patch_image.py
tests/       host tests (Unity), a bootloader simulator, tool tests
third_party/ CMSIS core and device headers
```

The layers, from the bottom:

1. `drivers` know the chip and nothing about the board.
2. `board` wires drivers to pins and peripheral instances, and returns handles.
3. `serial` and `app` work on those handles.
4. Each `main.c` is the composition root: it calls board, passes handles into app, and
   defines the interrupt handler as one line.

Fallible functions return result structs (`status`, `operation`, `source`, `code`, `line`),
so a failure says what failed, where, and with which hardware code.

## Building

Requirements: `arm-none-eabi-gcc` (13.2 or newer), CMake 3.20+, Python 3.

```bash
cmake -S . -B cmake-build-firmware-debug -DCMAKE_TOOLCHAIN_FILE=arm-none-eabi.cmake
cmake --build cmake-build-firmware-debug --target firmware      # application + firmware.bin
cmake --build cmake-build-firmware-debug --target bootloader    # bootloader
```

The build directory can be anything. CLion users can create two profiles, one per target.

## Running on the board

Flash the bootloader once with a debugger (probe-rs or OpenOCD, see `DEBUG.md`). After
that, applications go over the serial port:

1. Hold the blue USER button, press and release the black RESET button, and keep holding
   USER for about a second. The bootloader stays in upload mode.
2. Upload and start the image:

```bash
cd tools/app && cargo build --release
./target/release/app upload file=../../cmake-build-firmware-debug/firmware.bin boot
```

Without the button the bootloader starts the application if its image is valid. If a step
fails during startup, the LED blinks a code, the number of blinks being the failing step.

`tools/app/README.md` describes the tool, its commands and the protocol. `DEBUG.md` covers
debugging with OpenOCD and gdb under WSL.

## Tests

Host tests run on the PC against fake register blocks, with the driver calls wrapped where
a layer is tested on its own.

```bash
cmake -S tests -B tests/build-tests
cmake --build tests/build-tests
ctest --test-dir tests/build-tests
```

There are 43 test programs. They cover the drivers, flash (against a fake 512 KB chip),
serial, board wiring, the app, the bootloader protocol and handlers, and the Rust tool
against `proto_sim`, a C simulator of the bootloader. `TESTING.md` explains how to run one
test, a group, or the verbose output.

## Continuous integration

GitHub Actions (`.github/workflows/ci.yml`) runs on every push to `main` and on pull requests:

- both firmware targets, built in Debug and in `-Os`, with `-Werror`, and a size report
- the host tests (43 programs, with AddressSanitizer and UBSan)
- `cargo fmt --check`, `cargo clippy -D warnings` and `cargo test` for the Rust tool
- the function-size rule (`tools/check_function_length.py`, see `docs/coding-rule.md`)
- the vector table of both binaries (`tools/check_vector_table.py`): every interrupt line has a slot and
  each slot holds its own handler

## Status

Done: bootloader with verified upload, region-based flash API, board/serial/app split,
host tests.

Next: CI, DMA, ADC, an RTOS, and a logging layer that fills the `source` field of the
result structs.

Not verified on hardware: the latest board, serial and app refactor has been built and
tested on the host only.
