//
// Created by ateco on 13/12/2026.
//

#ifndef BLINK_BOARD_PWM_H
#define BLINK_BOARD_PWM_H

#include "board.h"
#include "rcc.h"
#include "pwm.h"

// PA0 = TIM2 channel 1, AF1: the line the servo is on. Enables the clocks, routes the pin and
// starts the timer with `config`. `out` is only valid when the result is BOARD_OK. TIM2 is
// given away once: a second call answers BOARD_ERR_TAKEN (code BOARD_TIM2) and touches
// nothing; a failed init gives it back.
[[nodiscard]]
Board_Result_t board_pwm_init(Pwm_t *out, const RCC_Clocks *clocks, const PWM_Config *config);

// Hands TIM2 back, so it can be taken again. Only the claim, not the hardware.
void board_pwm_release(void);

#endif //BLINK_BOARD_PWM_H
