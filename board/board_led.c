//
// Created by ateco on 12/12/2026.
//

#include "board_led.h"
#include "board_internal.h"
#include "gpio.h"
#include "rcc.h"

Board_Result_t board_led_init(void) {

    rcc_enable_gpioa(RCC);
    gpio_set_output(LED_PORT, BOARD_LED_PIN);
    gpio_set_speed(LED_PORT, BOARD_LED_PIN, GPIO_SPEED_LOW);

    return RESULT_OK();
}

void board_led_set(const bool state) {
    gpio_write(LED_PORT, BOARD_LED_PIN, state);
}
