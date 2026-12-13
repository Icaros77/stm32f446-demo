//
// Created by ateco on 12/12/2026.
//

#ifndef BLINK_BOARD_H
#define BLINK_BOARD_H

#include <stdint.h>

// NUCLEO-F446RE wiring. The only module that knows which pin is which and which peripheral
// sits behind it. Drivers know the chip, devices (mpu6050, servo) get their handles passed in.
//
// One header per feature (board_usart2.h, board_i2c1.h, ...) so a binary only sees, and only
// links, what it uses. This header holds what they all share: the result type.

typedef enum : uint8_t {
    BOARD_OK = 0u,
    BOARD_ERR_CLOCK,
    BOARD_ERR_SYSTICK,
    BOARD_ERR_USART2,
    BOARD_ERR_I2C1,
    BOARD_ERR_PWM,
} BOARD_STATUS;

// status: which step failed. code: the driver's own status (0 when board itself refused the
// arguments). line: where in board it was decided. source is left 0, like in Flash_Result_t.
typedef struct {
    BOARD_STATUS status;
    uint32_t source;
    uint32_t code;
    uint32_t line;
} Board_Result_t;

#endif //BLINK_BOARD_H
