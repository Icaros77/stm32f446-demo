//
// Created by ateco on 12/12/2026.
//

#ifndef BLINK_BOARD_I2C1_H
#define BLINK_BOARD_I2C1_H

#include "board.h"
#include "rcc.h"
#include "i2c.h"

// PB8 SCL / PB9 SDA, AF4, open drain with pull-ups. Fills the caller's `out`, board keeps no
// state. `out` is only written on BOARD_OK. I2C1 is given away once: a second call answers
// BOARD_ERR_TAKEN (code BOARD_I2C1) and touches nothing; a failed init gives it back.
[[nodiscard]]
Board_Result_t board_i2c1_init(I2c_t *out, const RCC_Clocks *clocks, const I2C_Config *config);

// Hands I2C1 back, so it can be taken again. Only the claim, not the hardware.
void board_i2c1_release(void);

#endif //BLINK_BOARD_I2C1_H
