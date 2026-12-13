//
// Created by ateco on 08/11/2026.
//
#include <stdint.h>
#include <stddef.h>

#include "stm32f4xx.h"
#include "fault.h"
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
// BOARD_STATUS value (1 clock, 2 systick, 3 usart2, 4 i2c1, 5 pwm); the rest start at 10.
enum {
    FAIL_SERIAL = 10,
    FAIL_MPU6050,
    FAIL_SERVO,
    FAIL_APP,
};

static RCC_Clocks clocks = {0};
static Uart_t usart2;
static uint8_t usart2_rx_storage[256];
static uint8_t usart2_tx_storage[256];
static Serial_t serial2;
static I2c_t i2c1;
static Pwm_t pwm;
static App_t app;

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

    switch (app_init(&app, &i2c1, &pwm, &serial2)) {
        case APP_OK: break;
        case APP_ERR_MPU6050: board_fail(FAIL_MPU6050);
        case APP_ERR_SERVO: board_fail(FAIL_SERVO);
        case APP_ERR_NULL: board_fail(FAIL_APP);
    }

    bool led_on = false;

    for (;;) {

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
