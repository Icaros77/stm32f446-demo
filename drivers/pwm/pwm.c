//
// Created by ateco on 04/12/2026.
//

#include "pwm.h"

#include <stdint.h>
#include <stddef.h>




static volatile uint32_t *pwm_ccr(TIM_TypeDef *t, const uint8_t channel) {
    switch (channel) {
        case 1: return &t->CCR1;
        case 2: return &t->CCR2;
        case 3: return &t->CCR3;
        case 4: return &t->CCR4;
        default: return nullptr;
    }
}


[[nodiscard]]
uint32_t pwm_timer_clock_hz(const uint32_t h_clock_hz, const uint32_t apb_hz) {

    // Assuming RCC_DCKCFGR TIMPRE bit is cleared;
    if (apb_hz > h_clock_hz) {
        return 0;
    }

    return h_clock_hz == apb_hz ? apb_hz : 2 * apb_hz;
}

[[nodiscard]]
PWM_STATUS pwm_calc_timing(
    const uint32_t timer_clock_hz,
    const PWM_Config *config,
    PWM_Timing *timing
) {

    if (config == nullptr || timing == nullptr) {
        return PWM_ERR_NULL;
    }

    if (timer_clock_hz == 0) {
        return PWM_ERR_CLOCK_ZERO;
    }

    if (config->tick_hz == 0) {
        return PWM_ERR_TICK_ZERO;
    }

    if (config->freq_hz == 0) {
        return PWM_ERR_FREQ_ZERO;
    }

    if (timer_clock_hz % config->tick_hz != 0) {
        return PWM_ERR_TICK_NOT_DIVISOR;
    }

    uint32_t psc = timer_clock_hz / config->tick_hz - 1u;

    if (psc > 0xFFFFu) {
        return PWM_ERR_PSC_OVERFLOW;
    }

    if ((config->tick_hz / config->freq_hz) < 2) {
        return PWM_ERR_FREQ_TOO_HIGH;
    }

    const uint32_t arr = config->tick_hz / config->freq_hz - 1u;

    if (arr > 0xFFFFu) {
        return PWM_ERR_ARR_OVERFLOW;
    }

    timing->psc = (uint16_t) psc;
    timing->arr = (uint16_t) arr;

    return PWM_OK;
}


[[nodiscard]]
PWM_STATUS pwm_init(
    Pwm_t *out,
    TIM_TypeDef *timer,
    const uint8_t channel,
    const PWM_Config *config,
    const uint32_t timer_clock_hz
) {
    if (out == nullptr || timer == nullptr || config == nullptr) {
        return PWM_ERR_NULL;
    }

    PWM_Timing timing = {0};

    const PWM_STATUS status = pwm_calc_timing(
        timer_clock_hz, config, &timing
    );

    if (status != PWM_OK) {
        return status;
    }

    volatile uint32_t *reg = pwm_ccr(timer, channel);

    if (reg == nullptr) {
        return PWM_ERR_CHANNEL;
    }

    timer->PSC = timing.psc;
    timer->ARR = timing.arr;

    const uint32_t shift = ((channel - 1u) & 1u) * 8u;
    const uint32_t ccer_bit = 1u << ((channel - 1u) * 4u);


    volatile uint32_t *ccmr = channel <= 2 ? &timer->CCMR1 : &timer->CCMR2;

    *ccmr &= ~((
        TIM_CCMR1_CC1S_Msk
        | TIM_CCMR1_OC1FE_Msk
        | TIM_CCMR1_OC1PE_Msk
        | TIM_CCMR1_OC1M_Msk
        | TIM_CCMR1_OC1CE_Msk
    ) << shift);

    *ccmr |= ((TIM_CCMR_PWM_MODE1 << TIM_CCMR1_OC1M_Pos) | (1 << TIM_CCMR1_OC1PE_Pos)) << shift;

    *reg = 0;

    timer->CCER |= ccer_bit;
    timer->CR1 |= TIM_CR1_ARPE_Msk;
    timer->EGR |= TIM_EGR_UG_Msk;

    timer->CR1 |= TIM_CR1_CEN_Msk;

    out->inner = timer;
    out->channel = channel;

    return PWM_OK;
}

[[nodiscard]]
PWM_STATUS pwm_set_pulse_ticks(const Pwm_t *pwm, const uint32_t ticks) {

    if (pwm == nullptr || pwm->inner == nullptr) {
        return PWM_ERR_NULL;
    }

    if (ticks > (pwm->inner->ARR + 1)) {
        return PWM_ERR_PULSE_RANGE;
    }

    volatile uint32_t *reg = pwm_ccr(pwm->inner, pwm->channel);

    if (reg == nullptr) {
        return PWM_ERR_CHANNEL;
    }

    *reg = ticks;

    return PWM_OK;
}