//
// Created by ateco on 12/12/2026.
//

#include "board_button.h"
#include "board_internal.h"
#include "gpio.h"
#include "rcc.h"

#define BUTTON_PORT GPIOC

Board_Result_t board_button_init(void) {

    // a pin is an input after reset, and the Nucleo has the pull-up on the board
    rcc_enable_gpioc(RCC);

    return RESULT_OK();
}

bool board_button_pressed(void) {
    return gpio_is_set_low(BUTTON_PORT, BOARD_BUTTON_PIN);
}
