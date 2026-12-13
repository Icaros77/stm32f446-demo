//
// Created by ateco on 13/12/2026.
//

#include "board_pwm.h"
#include "board_internal.h"
#include "gpio.h"

#include <stdatomic.h>

// static storage is a clear flag: nobody has taken TIM2 yet
static atomic_flag taken;

Board_Result_t board_pwm_init(Pwm_t *out, const RCC_Clocks *clocks, const PWM_Config *config) {

    if (out == nullptr || clocks == nullptr || config == nullptr) {
        return RESULT_FAILED(BOARD_ERR_PWM, 0u);
    }

    // the timer runs on twice the APB1 clock when APB1 is divided, the driver knows the rule
    const uint32_t timer_clock_hz = pwm_timer_clock_hz(clocks->hclk_hz, clocks->apb1_hz);

    if (timer_clock_hz == 0u) {
        return RESULT_FAILED(BOARD_ERR_PWM, 0u);
    }

    if (atomic_flag_test_and_set(&taken)) {
        return RESULT_FAILED(BOARD_ERR_TAKEN, BOARD_TIM2);
    }

    rcc_enable_gpioa(RCC);
    rcc_enable_tim2(RCC);

    gpio_set_alternate(GPIOA, 0u, 1u);

    auto const pwm_status = pwm_init(out, TIM2, 1u, config, timer_clock_hz);

    if (pwm_status != PWM_OK) {
        atomic_flag_clear(&taken);
        return RESULT_FAILED(BOARD_ERR_PWM, pwm_status);
    }

    return RESULT_OK();
}

void board_pwm_release(void) {
    atomic_flag_clear(&taken);
}
