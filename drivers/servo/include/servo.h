//
// Created by ateco on 05/12/2026.
//

#ifndef BLINK_SERVO_H
#define BLINK_SERVO_H

#include <stdint.h>

#include "pwm.h"

typedef enum {
    SERVO_OK = 0,
    SERVO_ERR_NULL,
    SERVO_ERR_CONFIG,
    SERVO_ERR_PWM,
} SERVO_STATUS;

typedef struct {
    uint16_t min_us;
    uint16_t max_us;
    int16_t min_deg;
    int16_t max_deg;
} Servo_Config;

typedef struct {
    Pwm_t *pwm;
    Servo_Config config;
} Servo_t;


[[nodiscard]]
SERVO_STATUS servo_init(Pwm_t *pwm, const Servo_Config *config, Servo_t *out);

[[nodiscard]]
SERVO_STATUS servo_set_angle(const Servo_t *servo, int16_t angle);



#define SERVO_CONFIG(min_usecond, max_usecond, min_degree, max_degree) ((Servo_Config) { \
    .min_us = (min_usecond),\
    .max_us = (max_usecond),\
    .min_deg = (min_degree),\
    .max_deg = (max_degree),\
})

#define SERVO_CONFIG_MG996R SERVO_CONFIG(600u, 2400u, 0u, 180u)

#endif //BLINK_SERVO_H
