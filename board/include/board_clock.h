//
// Created by ateco on 12/12/2026.
//

#ifndef BLINK_BOARD_CLOCK_H
#define BLINK_BOARD_CLOCK_H

#include "board.h"
#include "rcc.h"

#define BOARD_HSE_HZ 8000000u   // the ST-Link's MCO, used in bypass mode

// HSE (bypass) -> PLL -> 180 MHz, then SysTick. A binary that stays on the reset clock
// (the bootloader) does not call it and reads the clocks with rcc_clocks_read(RCC, 0u, ...).
[[nodiscard]]
Board_Result_t board_clock_init(RCC_Clocks *out);

#endif //BLINK_BOARD_CLOCK_H
