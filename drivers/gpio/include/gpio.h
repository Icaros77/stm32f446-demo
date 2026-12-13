//
// Created by ateco on 23/11/2026.
//

#ifndef BLINK_GPIO_H
#define BLINK_GPIO_H

#include <stdint.h>
#include <stdbool.h>

#include "stm32f4xx.h"

typedef enum {
    GPIO_SPEED_LOW = 0b00,
    GPIO_SPEED_MEDIUM = 0b01,
    GPIO_SPEED_HIGH = 0b10,
    GPIO_SPEED_VERY_HIGH = 0b11
} GPIO_SPEED;

typedef enum {
    GPIO_PULL_NONE = 0b00,
    GPIO_PULL_UP = 0b01,
    GPIO_PULL_DOWN = 0b10,
} GPIO_PULL;

typedef enum {
    GPIO_OTYPE_PUSH_PULL = 0,
    GPIO_OTYPE_OPEN_DRAIN = 1,
} GPIO_OTYPE;

void gpio_set_output(GPIO_TypeDef *port, uint32_t pin);
void gpio_write(GPIO_TypeDef *port, uint32_t pin, bool on);
void gpio_set_alternate(GPIO_TypeDef *port, uint32_t pin, uint32_t af);

// Analog mode (MODER = 0b11): the pin is cut off from the digital input and output stages, and
// the chip disables its pull resistors, so an ADC or DAC sees the pin and nothing else. Leaves
// every other pin, and every other register, alone.
void gpio_set_analog(GPIO_TypeDef *port, uint32_t pin);
void gpio_set_speed(GPIO_TypeDef *port, uint32_t pin, GPIO_SPEED speed);
void gpio_set_pull(GPIO_TypeDef *port, uint32_t pin, GPIO_PULL pull);
void gpio_set_output_type(GPIO_TypeDef *port, uint32_t pin, GPIO_OTYPE type);

[[nodiscard]]
bool gpio_is_set_high(const GPIO_TypeDef *port, uint32_t pin);

[[nodiscard]]
bool gpio_is_set_low(const GPIO_TypeDef *port, uint32_t pin);

#endif //BLINK_GPIO_H
