# To do

What the firmware still needs, and the electronics concepts to learn on the way. Each item is
meant to be built on the Nucleo-F446RE, host-tested where the logic allows it, and written up
in a short doc when it is done.

An item marked **[suggested]** was added as an idea and is not decided. The rest comes from the
plan. `[ ]` is open, `[x]` is done and kept for context.

The order already chosen: finish the refactor, CI (written, see Upkeep), then DMA, ADC, an RTOS
and an LLM project.
The logging layer is postponed on purpose.

## Done

- [x] Clock tree to 180 MHz, SysTick, GPIO, USART2 with interrupts, ring buffers
- [x] I2C master (400 kHz), MPU6050 driver, PWM driver, servo layer
- [x] HardFault capture
- [x] Flash driver with regions, image header and CRC, the bootloader and its UART protocol
- [x] The Rust upload tool
- [x] Layers: `drivers`, `board`, `serial`, `app`, one `main.c` per binary

## 1. Firmware infrastructure

- [x] **DMA driver** (`drivers/dma`): one stream, 8, 16 or 32-bit items, host-tested (53 tests), the clock enable.
- [x] `board_dma1` and `board_dma2`: the eight streams of each controller with a claim per
      stream, the clock and the NVIC line (11 tests each). The steps are written once, in
      `board_dma.c`; the two files hold what is different (registers, NVIC lines, clock). DMA2
      is the one ADC1 is served by.
- [x] `mic` (`app/`): the microphone as a stream of samples, on the scan, its timer and a `dma_ring`.
      Start and stop in the order that works (ring from 0, then the scan, then the timer; the
      other way to stop), `mic_irq` for the stream's handler (counts the halves and the errors,
      nothing that waits), `mic_service` for the main loop (after an overrun or a stream error:
      stop, ring from 0, start again, with the counts kept: `dropped`, `dma_errors`, `overruns`,
      `recoveries`), `mic_read`. `adc_dma_recover` is not used by it: the ring has to be back at 0
      between the stop and the start. 44 tests. And `mic_level`: offset, RMS, peak and clipping
      of a block of samples, pure arithmetic (17 tests). `mic_report`: the loudest
      levels over a second and the counts as one line (14 tests), with `common_format_field`
      (moved from `adc_monitor`, 10 tests). **Wired into `main.c`**: ADC2 channel 4 (A2), 16 kHz,
      1024-sample buffer, `DMA2_Stream2_IRQHandler` -> `mic_irq`, `mic_service` and the levels
      line (`mic_mean= mic_rms= mic_peak= mic_clip= blocks= drop= err= ovr= rec=`) once a second
      on the serial port. The `FAIL_*` blink codes now start at 13 (BOARD_STATUS goes to 12).
      Not on the board yet. Next: the packets.
- [x] `board_adc2_scan`: the mic path in one call. ADC2 reads a list of pins at a fixed rate
      (TIM8 TRGO as the trigger) and DMA2 stream 2 fills the caller's buffer; it brings up the
      parts and starts none of them. ADC2 and not ADC1 because ADC1 reads the internal channels
      once a second, and an ADC does one sequence at a time. The three ADCs share one divider
      (`ADCPRE` in `CCR`): the scan does not set it, `adc_common_verify` checks it is what the
      config says and refuses otherwise, so ADC1 has to be brought up first. 26 board tests, 9 for
      the check, 7 for the clock enables; ADC2 on DMA2 stream 2 channel 1 is from memory, to be
      checked against RM0390. The channel-to-pin code is shared with `board_adc1` (`board_adc.c`).
      TIM8 has no claim of its own yet (nothing else uses it).
- [ ] **DMA for the UART.** Done and host-tested: the `uart` hooks (`uart_dma_enable` /
      `_disable`, EIE tied to RX, `uart_data_address`), the `uart_dma` driver that pairs a UART
      with its streams, `board_usart2_dma_init` (stream 5 is RX and stream 6 is TX, channel 4;
      the table is from memory, check it against RM0390) and the DMA mode of `serial`
      (`serial_init_dma`: the stream's circular buffer is the receive ring, lap counting with
      the half and full transfer interrupts, TX in contiguous pieces of the ring). Left: wire it
      into `main.c` (the two stream handlers) and prove it with the loop test over the Pi 5;
      the IDLE flag and interrupt, if anything ends up using them.
- [x] **`dma_ring`** (`drivers/dma_ring`, 41 tests): the CPU's side of a circular buffer a stream
      fills (items written in all, lap counting from the half and full transfer interrupts,
      overrun with a `dropped` count, a contiguous run to read and consume). `serial`'s DMA
      mode uses it; the ADC scan will too.
- [ ] **`dma_ring` holds the `Dma_t`** of its stream, because the count needs two reads in a fixed
      order (the interrupt's floor, then the stream's position) and only the ring can make sure
      of it. That is right while the ring is only ever made for a DMA stream. If something else
      ever needs the same bookkeeping (a position that comes from somewhere else: a timer
      counter, a software writer), the ring has to be split: a pure counting core that takes the
      two reads as a pair, and the stream a thin layer over it. Look again before a second kind
      of user appears. The first likely one is the DAC: a circular memory-to-peripheral stream
      that plays a waveform from a buffer. There the CPU is the writer and the stream the reader,
      so the ring is the mirror image: it has to tell how much room is free to write without
      overtaking the stream, and `dma_ring_init` refuses such a stream today
      (`DMA_RING_BAD_DIRECTION`) because the counts would silently be wrong.
- [ ] `uart_dma_rx_head` (and `Uart_Dma_t.rx_size`, only set for it) is no longer used by
      `serial`: the ring reads the stream itself. Delete it with its tests, or keep it if
      something else wants the position.
- [ ] DMA for the SPI display, when there is one.
- [ ] **Logging layer.** Fill the `source` field of the result structs, replace the blink codes
      where a sink exists, sinks as a vtable with one target per sink driver. Needs one central
      `log_source.h`.
- [ ] **Result structs for the other drivers** (`i2c`, `rcc`, `pwm`, `servo`, `mpu6050`,
      `systick`, `gpio`, `image`), in the shape of flash, uart and serial.
- [ ] **Software timers** on top of SysTick, so the application schedules work by period and
      deadline and does not poll tick differences by hand.
- [ ] **Watchdog** (IWDG), and the reset reason (power-on, watchdog, software, brown-out) kept
      across a reset. [suggested]
- [ ] **NVIC priorities:** a plan for the priority levels and grouping that the RTOS will also
      need (which interrupts may call kernel functions). [suggested]
- [ ] **Low-power modes:** sleep, stop, wake by interrupt, and measuring the current.
      [suggested]
- [ ] **Persistent settings** in a flash sector (servo limits, calibration), with a version and
      a CRC, and wear in mind. [suggested]
- [ ] `memory_map.h`: one place for the flash and RAM addresses that now appear in the linker
      scripts, `image.h` and the bootloader.
- [ ] The `TIMPRE` bit (`RCC_DCKCFGR`): `pwm_timer_clock_hz` assumes it is 0.
- [ ] RCC refactor and remap.
- [ ] Memory protection unit (MPU): guard the stack, and turn a stack overflow into a fault with
      a message. [suggested]

## 2. Peripherals

- [ ] **SPI** driver, then the **display** on it, and the display as the way to choose the
      bootloader option (the USER button is a stopgap).
- [ ] **ADC:** single and scan conversion, DMA, the internal temperature and reference channels,
      and a note on its accuracy. First use: a potentiometer or a battery voltage divider.
      Done and host-tested: `gpio_set_analog`, `rcc_enable_adc1`, `rcc_enable_dma2`, and the
      `adc` driver (one ADC and the shared block: the clock divider with the 36 MHz limit, the
      internal channel switches, a sampling time from a minimum duration, the sequence, a
      single conversion; 68 tests) and `adc_units` (raw to millivolts, VDDA from VREFINT, the
      battery voltage, the temperature by the factory points and by the datasheet figures;
      26 tests; `adc_factory_read` is the one function there that reads memory), and
      `board_adc1`. Board takes a config: the resolution, the divider, and a list of channels
      with a sampling time each. It knows only the chip's fact of which pin a channel is on
      (IN0..7 PA0..7, IN8/9 PB0/1, IN10..15 PC0..5) and the claim; what is connected, and for
      how long it must be sampled, is the caller's. The driver refuses a sampling time under the
      datasheet minimum for channels 17 and 18, because it gives a wrong reading and no error.
      The application side is `adc_monitor` (in `app/`, 34 tests): it switches on the
      temperature sensor and the reference, measures the supply first, and works the
      potentiometer and the temperature (by the factory points and by the datasheet figures)
      out against it; the potentiometer's channel is a parameter. `main.c` calls it: the
      `Board_Adc1_Config` is PA1 at 144 cycles and channels 17 and 18 at 480, and once a second
      a line `vdda=.. pot=.. temp=.. temp_ds=..` (mV, mV, m degC, m degC) goes out on USART2.
      The conversions need 64-bit division, so the `adc` library links libgcc (the compiler's
      runtime, about 0.7 KB; the firmware grew from 10.9 to 14.6 KB at -Os). Left: check it on the board (the supply
      measured from VREFINT should read near 3300 mV, the temperature near the room's), then
      the scan with DMA.
      Confirmed against RM0390: the temperature sensor and VBAT share ADC1_IN18 (one at a
      time), and ADC1 is served by DMA2 stream 0 or 4, channel 0, so it needs `board_dma2` and
      `rcc_enable_dma2`, not DMA1. From the datasheet: the ADC clock is 36 MHz at most, so at
      90 MHz on APB2 the divider is 4 (22.5 MHz, 1.5 Msps at 12 bit); the temperature sensor
      needs at least 10 us of sampling, which at 22.5 MHz only the 480-cycle setting gives,
      and up to 10 us to start; slope 2.5 mV/degC, 0.76 V at 25 degC. Still to check: the
      trigger select values, the VBAT divider (taken as 4 here), the units of the VREFINT and
      VBAT sampling times (taken as microseconds), the overrun behaviour. The scan forces two
      things on the DMA work: the data-size field in `Dma_Config` (done: 8, 16 or 32 bit, with
      a check that both addresses suit it; 53 tests), and extracting `dma_ring` from
      `serial_dma` (done, see above), so the UART's DMA mode and the ADC scan sit on the same
      tested code.
      **Done and host-tested** (`adc_dma` 38 tests, `timer_trigger` 25 tests, and the scan,
      trigger and DMA-request functions of `adc`, 19 of its 87 tests): the scan paired with its
      stream, and the TIM8 TRGO that sets the sample rate. Not on the board yet. Confirmed: after an overrun the ADC refuses the rest of
      the transfer and every later one, until the DMA requests are turned off and on with the flag
      cleared (`adc_dma_recover`). Still to check against RM0390: the DDS and EOCS settings.
      The timer clock (for `timer_trigger`) is: with `TIMPRE` = 0, the bus clock when its
      prescaler is 1 and twice it otherwise; with `TIMPRE` = 1, the HCLK when the prescaler is 1,
      2 or 4 and four times the bus clock above that. At 90 MHz on APB2 (prescaler 2) and
      `TIMPRE` = 0, TIM8 runs at 180 MHz. `pwm_timer_clock_hz` assumes `TIMPRE` = 0 (see below).
      **First use of the scan: a MAX9814 microphone, recorded live.** Decided: 16 kHz (what the
      speech models on the Pi 5 expect), 16-bit samples, streamed live and not limited to a few
      seconds (the model has to hear the silences too), at 921600 baud (900000 would also work
      from the chip's side, it is exact at 45 MHz; 921600 is a standard rate on the Pi's side).
      The sample rate comes from a timer: TIM8 TRGO, `EXTSEL = 0b1110` (confirmed). The module's
      output sits at about 1.25 V with up to 2 Vpp (from memory: check its page), so the signal
      uses about 11 of the 12 bits; an RC low-pass of about 7 kHz in front of the pin keeps what
      is above 8 kHz from folding into the voice. Steps: `dma_ring`, `board_dma2`, the ADC scan
      and trigger bits, a timer-trigger driver for TIM8, `adc_dma`, the board wiring (`board_adc2_scan`;
      all done), the vector table made whole (done), the mic lib (`mic`, `mic_level`: done), wiring it into `main.c`
      with the interrupt handler for DMA2 stream 2 (done), the framed audio packets (sequence number,
      rate, CRC32) with the DMA serial mode wired into `main.c` (the C side: not done), and a `record`
      command in the Rust CLI that writes a 16 kHz mono 16-bit WAV file (done and tested on the host:
      `app record file=out.wav seconds=10 [port=] [baud=921600] [timeout=]`; packet format in
      `tools/app/cli/src/audio/mod.rs`: `A6 | seq u16 | rate u16 | count u16 | samples | crc32`, the
      crc over every byte before it; lost packets become silence in the file).
- [ ] **ADC data alignment** (`ALIGN`, bit 11 of `CR2`): the 12-bit result sits in the low bits of
      `DR` today (right-aligned, 0 to 4095). Left-aligned it sits in bits 15:4, so the samples fill
      the 16-bit range at any resolution (a full-scale input reads about 65520 at 12 bit and about
      65472 at 10 bit) with no CPU work, which would make the audio packets independent of the
      resolution setting. An `alignment` field in `Adc_Config`, with `adc_convert` and `adc_units`
      adjusted, if the packets need it; the mic works right-aligned.
- [ ] **Timer features beyond PWM:** input capture (measure a pulse or a frequency), quadrature
      encoder mode, one-pulse mode. [suggested]
- [ ] **DC motor** on its own timer (TIM3 or TIM4), with an H-bridge driver and direction.
- [ ] **CAN** (the F446 has two controllers), two nodes talking to each other. [suggested]
- [ ] **USB** device (CDC) as a second serial port, or to replace the ST-Link virtual port.
      [suggested]
- [ ] RTC with a backup domain, for a clock and for keeping a flag across a reset. [suggested]

## 3. Sensing and control

- [ ] **Digital filters:** moving average, IIR, FIR, in fixed point and with the FPU, tested
      against a reference in Python on the host. [suggested]
- [ ] **Sensor fusion** with the MPU6050 gyroscope and accelerometer: a complementary filter
      first, a Kalman filter after it. The servo then follows a stable angle and not a noisy
      one. [suggested]
- [ ] **PID control loop** with fixed timing: the servo position, then the DC motor speed with an
      encoder. Tuning, anti-windup, and the step response written up. [suggested]
- [ ] Servo calibration: the real MG996R limits and degree span, and the dead-band helper.

## 4. Real-time operating system

- [ ] A small **scheduler of my own** (PendSV context switch, two or three tasks) to see what an
      RTOS does underneath. [suggested]
- [ ] **FreeRTOS** (or another) ported to the Cortex-M4 with FPU: tasks for the sensor, the
      control loop and the serial port, queues between them, a mutex, a stack-size check.
- [ ] The classic problems, shown and fixed once each: priority inversion, a race on shared
      data, a deadlock. [suggested]
- [ ] The tests of the application move to run on the host with the RTOS replaced by a fake.

## 5. Wireless

The F446 has no radio, so this needs a module. [suggested as a whole]

- [ ] **A 2.4 GHz link** with an nRF24L01+ on SPI: a point-to-point link between two boards.
- [ ] **LoRa** (SX127x on SPI): range, spreading factor and data rate, and a link budget.
- [ ] **Bluetooth Low Energy** through a module on UART or a second chip, with a small GATT
      service for the sensor data.
- [ ] A framing and acknowledgement layer on the link, reusing the ideas of the upload protocol
      (frame, CRC, retry).
- [ ] **Over-the-air update:** the bootloader receives an image through the radio link.

## 6. Electronics concepts to learn on the way

Each concept is paired with something to build or measure, so it is not only reading.

- [ ] **Sampling:** Nyquist, aliasing, and quantisation. Sample a known signal with the ADC and
      show aliasing on purpose.
- [ ] **Analog input:** source impedance and the sampling time, the reference voltage, and a
      simple anti-aliasing RC filter.
- [ ] **Signals on a bus:** pull-up values and rise time on I2C (measure it with the scope or the
      logic analyzer), SPI modes (clock polarity and phase), and why 400 kHz works with the
      current pull-ups.
- [ ] **Motor drive:** a half-bridge, dead time, back-EMF and the flyback diode, current sensing
      with a shunt.
- [ ] **Power:** decoupling, a regulator against a switching supply, brown-out, and measured
      current in each low-power mode.
- [ ] **Clocks and timing:** jitter, crystal against RC oscillator accuracy, and what the PLL
      does to the clock.
- [ ] **Reading a schematic and a datasheet** for each part used (the pins, the absolute
      maximum ratings, the timing diagrams), noted in the doc of that driver.
- [ ] **EMC and layout basics:** ground and return paths, why long wires on SPI clocks fail.
      [suggested]

## 7. FPGA

Learned alongside the firmware, with the board as the processor next to it.

- [ ] A first design (counters, a PWM generator, a UART) in Verilog or VHDL, simulated and
      then run on a small FPGA board. [suggested: Verilog and an open toolchain]
- [ ] **The FPGA as an SPI peripheral** of the Nucleo: registers read and written from the
      firmware, like any other device driver.
- [ ] Something that is hard for the MCU and easy for the FPGA: a fast logic analyzer, a
      multi-channel PWM, or a quadrature decoder at a high rate.
- [ ] The same function once in C on the MCU and once in the FPGA, with the timing compared.

## 8. LLM project

- [ ] To be defined: what the board does in it (for example sensor data to a model, or a
      command from a model to the actuators), and where the model runs (a PC or a Raspberry
      Pi, with the board as the device).

## 9. Bootloader, firmware side

- [ ] **Entry through a RAM flag:** the application writes a magic value and resets, so an
      update needs no button.
- [ ] **The device-side framer:** a mirror of the Rust `UartFramer`, an incremental
      non-blocking frame reader, so `protocol` only dispatches.
- [ ] The image result structs, so the handlers return the real CRC, stack pointer and reset
      vector (and the `5u // tmp` placeholders go).
- [ ] `app_version` use, and rollback to the previous image. [suggested]
- [ ] An authenticated image (a signature check before the jump) as a step towards secure boot.
      [suggested]
- [ ] Practice rewrite of the transport as sans-IO and as the ring-buffer variant.

## Upkeep (not firmware)

- [x] CI (`.github/workflows/ci.yml`): both firmware targets in Debug and `-Os` with `-Werror`
      and a size report, the host tests, `cargo fmt`, `clippy` and `cargo test`, and the
      function-size rule.
- [x] `tools/check_function_length.py` (see `coding-rule.md`).
- [x] The vector table in `startup.c` is whole (113 slots, it ended at the USART2 line, so any
      later line, DMA2 included, would have fetched its handler from the fill bytes), written by
      IRQ number, with a weak handler for every stream of DMA1 and DMA2; and
      `tools/check_vector_table.py`, run in CI on both binaries, checks the built object slot by
      slot against the CMSIS header.
- [x] `cargo fmt` over the Rust workspace, and one line ending (LF) for the whole project.
- [ ] Commit `docs/` and link it from the README.
- [ ] Build settings: `-ffunction-sections -fdata-sections` with `--gc-sections`, and a default
      build type in `CMakeLists.txt` (CI sets `Debug` and `MinSizeRel` itself).
- [ ] Lines over 100 characters; the host `-Wconversion` warnings in `i2c.c` and `pwm.c`.
- [ ] Static analysis in CI (`clang-tidy` or `cppcheck`), and a coverage report for the host
      tests. [suggested]
- [ ] A CI badge in the README, once the first run has passed.
- [ ] The leftovers in the code: the `5u // tmp` placeholders, the `switch` without a `break`
      in the bootloader poll loop, the empty `logger.c`, and the type names that miss `_t`.
- [ ] Test leftovers: `tests/gtest`, the single cmocka test, and the redundant
      `tests/.gitignore`.
- [ ] A protocol document and `testing.md`; move `DEBUG.md` into `docs/`; go deeper into the
      function-size rule.
