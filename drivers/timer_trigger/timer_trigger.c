//
// Created by ateco on 14/12/2026.
//

#include "timer_trigger.h"

constexpr uint32_t COUNTER_RANGE = 65536u;          // PSC + 1 and ARR + 1 each go up to this
constexpr uint32_t TRGO_ON_UPDATE = 0x2u;           // MMS = 0b010

// n / d rounded to the nearest, halves up. Written as quotient and remainder because n + d / 2 would
// pass 32 bits for a clock near the top of the range.
[[nodiscard]]
static uint32_t divide_rounded(const uint32_t n, const uint32_t d) {
    const uint32_t remainder = n % d;
    const uint32_t quotient = n / d;

    return remainder >= d - remainder ? quotient + 1u : quotient;
}

TIMER_TRIGGER_STATUS timer_trigger_calc(
    const uint32_t timer_clock_hz, const uint32_t rate_hz, uint16_t *psc, uint16_t *arr, uint32_t *actual_hz
) {

    if (psc == nullptr || arr == nullptr || actual_hz == nullptr) {
        return TIMER_TRIGGER_ERR_NULL;
    }

    // a clock of 0 is refused here too: any rate of 1 or more is above it
    if (rate_hz == 0u || rate_hz > timer_clock_hz) {
        return TIMER_TRIGGER_ERR_RATE;
    }

    // clocks per period, rounded to the nearest (1 or more: the rate is not above the clock)
    const uint32_t clocks = divide_rounded(timer_clock_hz, rate_hz);

    // the smallest prescaler that lets the period fit in 16 bits: the period is as long as it can be,
    // which makes the rounding error as small as it can be. At most 65536 for any 32-bit clock and
    // rate, so every rate from 1 Hz up is reachable
    const uint32_t divider = clocks / COUNTER_RANGE + (clocks % COUNTER_RANGE != 0u ? 1u : 0u);
    const uint32_t ticks = divide_rounded(clocks, divider);

    *psc = (uint16_t)(divider - 1u);
    *arr = (uint16_t)(ticks - 1u);
    *actual_hz = divide_rounded(divide_rounded(timer_clock_hz, divider), ticks);

    return TIMER_TRIGGER_OK;
}

TIMER_TRIGGER_STATUS timer_trigger_init(
    Timer_Trigger_t *out, TIM_TypeDef *timer, const uint32_t timer_clock_hz, const uint32_t rate_hz
) {

    if (out == nullptr || timer == nullptr) {
        return TIMER_TRIGGER_ERR_NULL;
    }

    uint16_t psc;
    uint16_t arr;
    uint32_t actual_hz;
    auto const calculated = timer_trigger_calc(timer_clock_hz, rate_hz, &psc, &arr, &actual_hz);

    if (calculated != TIMER_TRIGGER_OK) {
        return calculated;
    }

    timer->CR1 = 0u;
    timer->PSC = psc;
    timer->ARR = arr;
    timer->CR2 = TRGO_ON_UPDATE << TIM_CR2_MMS_Pos;
    timer->EGR = TIM_EGR_UG;                // loads PSC and ARR now, not at the end of the first period

    out->timer = timer;
    out->rate_hz = actual_hz;

    return TIMER_TRIGGER_OK;
}

void timer_trigger_start(Timer_Trigger_t *trigger) {
    trigger->timer->CR1 |= TIM_CR1_CEN;
}

void timer_trigger_stop(Timer_Trigger_t *trigger) {
    trigger->timer->CR1 &= ~(uint32_t)TIM_CR1_CEN;
}
