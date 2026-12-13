//
// Created by ateco on 12/12/2026.
//

#ifndef BLINK_BOARD_INTERNAL_H
#define BLINK_BOARD_INTERNAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "stm32f4xx.h"
#include "board.h"

// Shared by the board .c files only, never included from outside the module.

#define LED_PORT GPIOA

#define RESULT_OK() ((Board_Result_t){0})
#define RESULT_FAILED(failed_status, driver_code) ((Board_Result_t){ \
    .status = (failed_status), .code = (uint32_t)(driver_code), .line = __LINE__ \
})

#endif //BLINK_BOARD_INTERNAL_H
