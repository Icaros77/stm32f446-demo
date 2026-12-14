//
// Created by ateco on 14/12/2026.
//

#ifndef BLINK_TIMER_TRIGGER_H
#define BLINK_TIMER_TRIGGER_H

#include <stdbool.h>
#include <stdint.h>

#include "stm32f4xx.h"

// SKETCH: written to be looked at, not tested yet.
//
// A timer that does nothing but tick at a fixed rate and say so on its TRGO output (its update
// event), which another peripheral takes as its trigger: here the ADC, so a conversion starts
// every period with no software in the way and no jitter. It has no pins and no interrupt.
//
// The rate is what sets the sample rate of a scan: 16 kHz is 11250 ticks of an APB2 timer clock of
// 180 MHz, exact. A rate that does not divide the clock is rounded to the nearest, and the rate
// that came out is in the handle.

typedef enum : uint8_t {
    TIMER_TRIGGER_OK = 0u,
    TIMER_TRIGGER_ERR_NULL,
    TIMER_TRIGGER_ERR_RATE,     // a rate or a clock of 0, or a rate above the clock
} TIMER_TRIGGER_STATUS;

typedef struct {
    TIM_TypeDef *timer;
    uint32_t rate_hz;           // the rate it really has, after rounding
} Timer_Trigger_t;

// The prescaler and the period (the values written to PSC and ARR: the timer counts PSC + 1 clocks
// per tick and ARR + 1 ticks per period) that give `rate_hz` from `timer_clock_hz`, with the
// smallest prescaler that fits (the finest steps). `actual_hz` is the rate they give. Pure
// arithmetic. TIMER_TRIGGER_ERR_RATE when the rate or the clock is 0, or the rate is above the
// clock; any rate from 1 Hz up to the clock is reachable. Nothing is written on an error.
[[nodiscard]]
TIMER_TRIGGER_STATUS timer_trigger_calc(
    uint32_t timer_clock_hz, uint32_t rate_hz, uint16_t *psc, uint16_t *arr, uint32_t *actual_hz
);

// Sets the period and TRGO = update. The timer is not started. `out` is only written on OK.
[[nodiscard]]
TIMER_TRIGGER_STATUS timer_trigger_init(Timer_Trigger_t *out, TIM_TypeDef *timer, uint32_t timer_clock_hz, uint32_t rate_hz);

// Starts and stops the counting. A stopped timer keeps its count and gives no trigger.
void timer_trigger_start(Timer_Trigger_t *trigger);
void timer_trigger_stop(Timer_Trigger_t *trigger);

#endif //BLINK_TIMER_TRIGGER_H
