//
// Created by ateco on 12/12/2026.
//

#ifndef BLINK_BOARD_BUTTON_H
#define BLINK_BOARD_BUTTON_H

#include <stdbool.h>
#include "board.h"

#define BOARD_BUTTON_PIN 13u    // PC13, the blue button, low = pressed

[[nodiscard]]
Board_Result_t board_button_init(void);

[[nodiscard]]
bool board_button_pressed(void);

#endif //BLINK_BOARD_BUTTON_H
