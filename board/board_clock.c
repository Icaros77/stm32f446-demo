//
// Created by ateco on 12/12/2026.
//

#include "board_clock.h"
#include "board_internal.h"
#include "systick.h"

Board_Result_t board_clock_init(RCC_Clocks *out) {

    if (out == nullptr) {
        return RESULT_FAILED(BOARD_ERR_CLOCK, 0u);
    }

    auto const config = RCC_CONFIG_180MHZ;
    auto const rcc_status = rcc_clock_init(RCC, FLASH, PWR, &config, out);

    if (rcc_status != RCC_OK) {
        return RESULT_FAILED(BOARD_ERR_CLOCK, rcc_status);
    }

    auto const systick_status = systick_init(SysTick, out->hclk_hz);

    if (systick_status != SYSTICK_OK) {
        return RESULT_FAILED(BOARD_ERR_SYSTICK, systick_status);
    }

    return RESULT_OK();
}
