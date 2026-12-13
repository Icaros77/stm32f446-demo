//
// Created by ateco on 05/12/2026.
//

#include "servo.h"

#include <stddef.h>


[[nodiscard]]
SERVO_STATUS servo_init(Pwm_t *pwm, const Servo_Config *config, Servo_t *out) {

    if (pwm == nullptr || pwm->inner == nullptr || config == nullptr || out == nullptr) {
        return SERVO_ERR_NULL;
    }

    if (config->min_us >= config->max_us) {
        return SERVO_ERR_CONFIG;
    }

    if (config->min_deg >= config->max_deg) {
        return SERVO_ERR_CONFIG;
    }

    out->pwm = pwm;
    out->config = *config;

    return SERVO_OK;
}


[[nodiscard]]
SERVO_STATUS servo_set_angle(const Servo_t *servo, int16_t angle) {

    if (servo == nullptr || servo->pwm == nullptr || servo->pwm->inner == nullptr) {
        return SERVO_ERR_NULL;
    }

    if (angle < servo->config.min_deg) {
        angle = servo->config.min_deg;
    }

    if (angle > servo->config.max_deg) {
        angle = servo->config.max_deg;
    }

    const uint32_t offset = (uint32_t)(angle - servo->config.min_deg);
    const uint32_t span_us = (uint32_t)(servo->config.max_us - servo->config.min_us);
    const uint32_t span_deg = (uint32_t)((int32_t) servo->config.max_deg - servo->config.min_deg);

    const uint32_t ticks = servo->config.min_us + offset * span_us / span_deg;

    const PWM_STATUS status = pwm_set_pulse_ticks(servo->pwm, ticks);

    if (status != PWM_OK) {
        return SERVO_ERR_PWM;
    }

    return SERVO_OK;
}