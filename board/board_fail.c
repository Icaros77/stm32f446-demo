//
// Created by ateco on 12/12/2026.
//

#include "board_fail.h"
#include "board_led.h"
#include "board_internal.h"
#include "gpio.h"
#include "rcc.h"

static void busy_delay(const uint32_t nops) {

    for (uint32_t i = 0u; i < nops; i++) {
        __asm volatile ("nop");
    }
}

void board_fail(const uint32_t code) {

    constexpr uint32_t blink_nops = 200000u;
    constexpr uint32_t pause_nops = 100000000u;

    rcc_enable_gpioa(RCC);
    gpio_set_output(LED_PORT, BOARD_LED_PIN);

    for (;;) {
        for (uint32_t i = 0u; i < code; i++) {
            gpio_write(LED_PORT, BOARD_LED_PIN, true);
            busy_delay(blink_nops);
            gpio_write(LED_PORT, BOARD_LED_PIN, false);
            busy_delay(blink_nops);
        }

        busy_delay(pause_nops);
    }
}
