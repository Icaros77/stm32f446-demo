//
// Created by ateco on 04/12/2026.
//

#ifndef BLINK_PWM_H
#define BLINK_PWM_H

#include <stdint.h>
#include "stm32f4xx.h"


typedef enum {
    PWM_OK = 0,
    PWM_ERR_NULL,
    PWM_ERR_FREQ_ZERO,
    PWM_ERR_FREQ_TOO_HIGH,
    PWM_ERR_PSC_OVERFLOW,
    PWM_ERR_ARR_OVERFLOW,
    PWM_ERR_CLOCK_ZERO,
    PWM_ERR_TICK_ZERO,
    PWM_ERR_TICK_NOT_DIVISOR,
    PWM_ERR_CHANNEL,
    PWM_ERR_PULSE_RANGE,
} PWM_STATUS;

typedef struct {
    uint32_t freq_hz;
    uint32_t tick_hz;
} PWM_Config;

typedef struct {
    uint16_t psc;
    uint16_t arr;
} PWM_Timing;

typedef struct {
    TIM_TypeDef *inner;
    uint8_t channel;
} Pwm_t;

[[nodiscard]]
PWM_STATUS pwm_calc_timing(
    uint32_t timer_clock_hz,
    const PWM_Config *config,
    PWM_Timing *timing
);

[[nodiscard]]
PWM_STATUS pwm_init(
    Pwm_t *out,
    TIM_TypeDef *timer,
    uint8_t channel,
    const PWM_Config *config,
    uint32_t timer_clock_hz
);

[[nodiscard]]
PWM_STATUS pwm_set_pulse_ticks(const Pwm_t *pwm, uint32_t ticks);

[[nodiscard]]
uint32_t pwm_timer_clock_hz(uint32_t h_clock_hz, uint32_t apb_hz);



#define PWM_CONFIG_SERVO(frequency_hz, ticking_hz) ((PWM_Config) { \
    .freq_hz = (frequency_hz), \
    .tick_hz = (ticking_hz), \
})

#define PWM_CONFIG_SERVO_50_HZ PWM_CONFIG_SERVO(50u, 1000000u)

#define TIM_CCMR_PWM_MODE1 0b110u
#endif //BLINK_PWM_H
