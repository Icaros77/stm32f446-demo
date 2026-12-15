//
// Created by ateco on 08/11/2026.
//
#include <stdint.h>
#include <stddef.h>

#include "stm32f4xx.h"
#include "common.h"
#include "fault.h"
#include "adc_monitor.h"
#include "mic.h"
#include "mic_level.h"
#include "mic_report.h"
#include "board_adc1.h"
#include "board_adc2_scan.h"
#include "board_clock.h"
#include "board_fail.h"
#include "board_i2c1.h"
#include "board_led.h"
#include "board_mco1.h"
#include "board_pwm.h"
#include "board_usart2.h"
#include "systick.h"
#include "app.h"

__attribute__((used))
static ErrorFrame error_frame = {0};

__attribute__((used))
static ErrorFrameStatus error_frame_status = {0};

// What the LED blinks when the firmware cannot start. A failing board step blinks its own
// BOARD_STATUS value (1 clock, 2 systick, 3 usart2, 4 i2c1, 5 pwm, 7 dma, 9 adc1, 10 adc2,
// 11 adc_dma, 12 timer); the rest start at 13.
enum {
    FAIL_SERIAL = 13,
    FAIL_MPU6050,
    FAIL_SERVO,
    FAIL_APP,
    FAIL_ADC_MONITOR,
    FAIL_MIC,
};

// The potentiometer is on the Nucleo's A1 pin: PA1, ADC1 channel 1 (PA0 is the servo's)
constexpr uint8_t POTENTIOMETER_CHANNEL = 1u;

// How often the analog readings are written to the serial port
constexpr uint32_t ADC_REPORT_PERIOD_MS = 1000u;

// The microphone (a MAX9814 on the Nucleo's A2: PA4, ADC2 channel 4), at 16 kHz, what the speech
// models on the Pi 5 expect. The module's output sits at about 1.25 V, in the middle of the range.
constexpr uint8_t MIC_CHANNEL = 4u;
constexpr uint32_t MIC_SAMPLE_RATE_HZ = 16000u;

// 1024 samples: 64 ms, and the interrupt comes every 32 ms. The loop has to come back to read within
// that, or the stream laps what was not read (counted as `drop`).
constexpr uint16_t MIC_BUFFER_ITEMS = 1024u;

// Samples measured at a time (16 ms), and how often the levels are written to the serial port
constexpr size_t MIC_BLOCK_SAMPLES = 256u;
constexpr uint32_t MIC_REPORT_PERIOD_MS = 1000u;

static RCC_Clocks clocks = {0};
static Uart_t usart2;
static uint8_t usart2_rx_storage[256];
static uint8_t usart2_tx_storage[256];
static Serial_t serial2;
static I2c_t i2c1;
static Pwm_t pwm;
static App_t app;
static Adc_t adc1;
static Adc_Monitor_t adc_monitor;
static uint32_t last_adc_report_ms;
static Board_Adc2_Scan_t mic_scan;
static Mic_t mic;
static Mic_Report_t mic_report;
static uint16_t mic_buffer[MIC_BUFFER_ITEMS];
static uint32_t last_mic_report_ms;

// What this firmware reads from ADC1 and for how long it samples each: the potentiometer, then the
// internal reference and the temperature sensor, whose sampling times the monitor knows.
static const Board_Adc_Channel adc_channels[] = {
    {.channel = POTENTIOMETER_CHANNEL, .sample_time = ADC_MONITOR_POTENTIOMETER_SAMPLE_TIME},
    {.channel = ADC_CHANNEL_VREFINT, .sample_time = ADC_MONITOR_INTERNAL_SAMPLE_TIME},
    {.channel = ADC_CHANNEL_TEMPERATURE, .sample_time = ADC_MONITOR_INTERNAL_SAMPLE_TIME},
};

// 12 bit, and the fastest ADC clock the chip allows (APB2 / 4 = 22.5 MHz)
static const Board_Adc1_Config adc1_config = {
    .adc = {.resolution = ADC_RES_12BIT},
    .prescaler = ADC_PRESCALER_DIV4,
    .channels = adc_channels,
    .channel_count = sizeof adc_channels / sizeof adc_channels[0],
};

// 144 cycles at 22.5 MHz is 6.4 us: the module's output can drive the sampling capacitor in that
// time (to be checked on the board), and one conversion in 62.5 us is a long way inside it.
static const Board_Adc_Channel mic_channels[] = {
    {.channel = MIC_CHANNEL, .sample_time = ADC_SAMPLE_144_CYCLES},
};

// The shared divider is ADC1's: the scan only checks that it is what it asks for
static const Board_Adc2_Scan_Config mic_scan_config = {
    .adc = {.resolution = ADC_RES_12BIT},
    .prescaler = ADC_PRESCALER_DIV4,
    .channels = mic_channels,
    .channel_count = sizeof mic_channels / sizeof mic_channels[0],
    .sample_rate_hz = MIC_SAMPLE_RATE_HZ,
};

[[maybe_unused]]
static void fault_bus(void) {
    (void)*(volatile uint32_t *)0x30000000u;
}

[[maybe_unused]]
static void fault_div0(void) {
    SCB->CCR |= SCB_CCR_DIV_0_TRP_Msk;
    const volatile int d = 0;
    const volatile int x = 10 / d;
    (void)x;
}

[[maybe_unused]]
static void fault_undef(void) {
    __builtin_trap();
}

[[maybe_unused]]
static void fault_state(void) {
    auto const f = (void (*)())0x08000000u;
    f();
}

// ADC1 for the potentiometer and the internal channels, and the monitor on top of it
static void analog_init(void) {

    auto const adc1_result = board_adc1_init(&adc1, &clocks, &adc1_config);

    if (adc1_result.status != BOARD_OK) {
        board_fail(adc1_result.status);
    }

    const Adc_Monitor_Config monitor_config = {
        .factory = adc_factory_read(),
        .potentiometer_channel = POTENTIOMETER_CHANNEL,
        .countdown = COMMON_WAIT_DEFAULT,
    };

    if (adc_monitor_init(&adc_monitor, &adc1, &monitor_config, systick_get_ticks()).status != ADC_MONITOR_OK) {
        board_fail(FAIL_ADC_MONITOR);
    }
}

// The microphone on ADC2: after ADC1, which sets the divider they share. It starts sampling here.
static void mic_setup(void) {

    auto const scan_result = board_adc2_scan_init(&mic_scan, &clocks, &mic_scan_config);

    if (scan_result.status != BOARD_OK) {
        board_fail(scan_result.status);
    }

    if (mic_init(&mic, &mic_scan.pair, &mic_scan.timer, mic_buffer, MIC_BUFFER_ITEMS).status != MIC_OK
        || mic_start(&mic).status != MIC_OK) {
        board_fail(FAIL_MIC);
    }
}

// Every pass of the loop: restart the stream if it broke, measure what came in (in blocks of
// MIC_BLOCK_SAMPLES), and once per MIC_REPORT_PERIOD_MS write the levels and the counts.
static void mic_step(const uint32_t now_ms) {

    // a restart that fails is tried again by the next pass, and mic_stats counts what was lost
    (void)mic_service(&mic);

    uint16_t block[MIC_BLOCK_SAMPLES];
    const size_t got = mic_read(&mic, block, MIC_BLOCK_SAMPLES);
    Mic_Level_t level;

    // the 12-bit range ends at 4095: a sample there (or at 0) is the ADC at its limit
    if (got != 0u && mic_level_measure(block, got, 4095u, &level)) {
        mic_report_add(&mic_report, &level);
    }

    if (now_ms - last_mic_report_ms < MIC_REPORT_PERIOD_MS) {
        return;
    }

    last_mic_report_ms = now_ms;

    Mic_Stats_t stats;
    mic_stats(&mic, &stats);

    char line[128];
    const size_t len = mic_report_format_line(&mic_report, &stats, line, sizeof line);

    mic_report = (Mic_Report_t){0};

    (void)serial_write(&serial2, (const uint8_t *)line, len);
}

// Once per ADC_REPORT_PERIOD_MS: measure and write the line. A round that fails (the internal
// channels are not up yet, or a conversion timed out) is skipped, and the next one is a period later.
static void analog_step(const uint32_t now_ms) {

    if (now_ms - last_adc_report_ms < ADC_REPORT_PERIOD_MS) {
        return;
    }

    // set before measuring: a round that keeps failing must not be retried on every pass of the loop
    last_adc_report_ms = now_ms;

    Adc_Reading_t reading;

    if (adc_monitor_measure(&adc_monitor, now_ms, &reading).status != ADC_MONITOR_OK) {
        return;
    }

    char line[64];
    const size_t len = adc_monitor_format_line(&reading, line, sizeof line);

    (void)serial_write(&serial2, (const uint8_t *)line, len);
}

int main(void) {

    SCB->SHCSR |= SCB_SHCSR_MEMFAULTENA_Msk
                | SCB_SHCSR_BUSFAULTENA_Msk
                | SCB_SHCSR_USGFAULTENA_Msk;

    // I need to create a log system
    // Because it allows me to debug specific errors of a lib
    // for example APP only knows "blick twice for RCC failure then wait 5s and blink X times for speciifc error"
    // I will create a log lib that holds these information
    // later we can then send the log to my Pi5? or store in flash?
    // or just as a static LogError ?

    auto const clock_result = board_clock_init(&clocks);

    if (clock_result.status != BOARD_OK) {
        board_fail(clock_result.status);
    }

    auto const led_result = board_led_init();

    if (led_result.status != BOARD_OK) {
        board_fail(led_result.status);
    }

    board_mco1_enable();

    auto const usart2_result = board_usart2_init(&usart2, &clocks, 115200u);

    if (usart2_result.status != BOARD_OK) {
        board_fail(usart2_result.status);
    }

    auto const serial_result = serial_init(
        &serial2, &usart2,
        usart2_rx_storage, sizeof usart2_rx_storage,
        usart2_tx_storage, sizeof usart2_tx_storage
    );

    if (serial_result.status != SERIAL_OK) {
        board_fail(FAIL_SERIAL);
    }

    auto const i2c1_result = board_i2c1_init(&i2c1, &clocks, &I2C1_CONFIG_400Kz_FAST_MODE);

    if (i2c1_result.status != BOARD_OK) {
        board_fail(i2c1_result.status);
    }

    auto const pwm_result = board_pwm_init(&pwm, &clocks, &PWM_CONFIG_SERVO_50_HZ);

    if (pwm_result.status != BOARD_OK) {
        board_fail(pwm_result.status);
    }

    analog_init();
    mic_setup();

    switch (app_init(&app, &i2c1, &pwm, &serial2)) {
        case APP_OK: break;
        case APP_ERR_MPU6050: board_fail(FAIL_MPU6050);
        case APP_ERR_SERVO: board_fail(FAIL_SERVO);
        case APP_ERR_NULL: board_fail(FAIL_APP);
    }

    bool led_on = false;

    for (;;) {

        analog_step(systick_get_ticks());
        mic_step(systick_get_ticks());

        if (app_step(&app, systick_get_ticks())) {
            led_on = !led_on;
            board_led_set(led_on);
        }
    }
}

[[noreturn]]
void hardfault_c(uint32_t *frame) {

    fault_capture(
        &error_frame,
        &error_frame_status,
        frame,
        SCB->CFSR,
        SCB->HFSR,
        SCB->MMFAR,
        SCB->BFAR,
        SCB->ICSR
    );

    for (;;) {}
}

__attribute__((naked)) void HardFault_Handler(void) {
    __asm volatile(
        "tst lr, #4     \n"
        "ite eq         \n"
        "mrseq r0, msp  \n"
        "mrsne r0, psp  \n"
        "b hardfault_c  \n"
    );
}

void MemManage_Handler(void) __attribute__((alias("HardFault_Handler")));
void BusFault_Handler(void) __attribute__((alias("HardFault_Handler")));
void UsageFault_Handler(void) __attribute__((alias("HardFault_Handler")));


void USART2_IRQHandler(void) {
    serial_irq(&serial2);
}

// DMA2 stream 2: the microphone's samples (the ADC2 scan)
void DMA2_Stream2_IRQHandler(void) {
    mic_irq(&mic);
}
