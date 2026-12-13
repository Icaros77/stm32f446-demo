//
// Created by ateco on 12/12/2026.
//

#ifndef BLINK_BOARD_LED_H
#define BLINK_BOARD_LED_H

#include <stdbool.h>
#include "board.h"

#define BOARD_LED_PIN 5u        // PA5, the green LED (LD2)

[[nodiscard]]
Board_Result_t board_led_init(void);

void board_led_set(bool state);

#endif //BLINK_BOARD_LED_H
