//
// Created by ateco on 13/12/2026.
//

#include "board_mco1.h"
#include "board_internal.h"
#include "gpio.h"
#include "rcc.h"

void board_mco1_enable(void) {

    rcc_mco1_enable(RCC, RCC_MCO1_SRC_PLL, RCC_MCO1_DIV_5);
    rcc_enable_gpioa(RCC);
    gpio_set_alternate(GPIOA, 8u, 0u);
    gpio_set_speed(GPIOA, 8u, GPIO_SPEED_HIGH);
}
