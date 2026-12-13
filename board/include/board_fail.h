//
// Created by ateco on 12/12/2026.
//

#ifndef BLINK_BOARD_FAIL_H
#define BLINK_BOARD_FAIL_H

#include <stdint.h>

// Blinks the LED `code` times, pauses, and does it again, forever. Enables the LED itself,
// so it works even when board_led_init was never reached.
[[noreturn]]
void board_fail(uint32_t code);

#endif //BLINK_BOARD_FAIL_H
