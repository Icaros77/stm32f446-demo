//
// Created by ateco on 23/11/2026.
//

#include <stdint.h>
#include <stdbool.h>

#include "i_assert.h"
#include "gpio.h"



void gpio_set_output(GPIO_TypeDef *port, uint32_t pin) {

    ASSERT(pin <= 15);

    port->MODER &= ~(GPIO_MODER_MODER0_Msk << (pin * 2));
    port->MODER |= GPIO_MODER_MODER0_0 << (pin * 2);
}

void gpio_write(GPIO_TypeDef *port, uint32_t pin, bool on) {

    ASSERT(pin <= 15);

    if (on) {
        port->BSRR = GPIO_BSRR_BS0 << pin;
    } else {
        port->BSRR = GPIO_BSRR_BR0 << pin;
    }
}

void gpio_set_alternate(GPIO_TypeDef *port, uint32_t pin, uint32_t af) {

    ASSERT(pin <= 15);
    ASSERT(af <= 15);

    port->MODER &= ~(GPIO_MODER_MODER0_Msk << (pin * 2));
    port->MODER |= GPIO_MODER_MODER0_1 << (pin * 2);

    uint32_t shift = (pin % 8) * 4;
    uint32_t af_reg = pin / 8; // gives back either 0 or 1

    port->AFR[af_reg] &= ~(GPIO_AFRL_AFSEL0_Msk << shift);
    port->AFR[af_reg] |= af << shift;
}

void gpio_set_analog(GPIO_TypeDef *port, uint32_t pin) {

    ASSERT(pin <= 15);

    port->MODER |= (uint32_t)GPIO_MODER_MODER0_Msk << (pin * 2);
}

void gpio_set_speed(GPIO_TypeDef *port, uint32_t pin, GPIO_SPEED speed) {
    ASSERT(pin <= 15);
    ASSERT(speed <= 3);

    uint32_t shift = pin * 2;

    port->OSPEEDR &= ~(GPIO_OSPEEDR_OSPEED0_Msk << shift);
    port->OSPEEDR |= (uint32_t)speed << shift;
}

void gpio_set_pull(GPIO_TypeDef *port, uint32_t pin, GPIO_PULL pull) {

    ASSERT(pin <= 15u);
    ASSERT(pull <= 2u);

    uint32_t shift = pin * 2;

    port->PUPDR &= ~(GPIO_PUPDR_PUPD0_Msk << shift);
    port->PUPDR |= pull << shift;
}

void gpio_set_output_type(GPIO_TypeDef *port, uint32_t pin, GPIO_OTYPE type) {
    ASSERT(pin <= 15u);
    ASSERT(type <= 1u);

    port->OTYPER &= ~(GPIO_OTYPER_OT0_Msk << pin);
    port->OTYPER |= type << pin;
}


[[nodiscard]]
bool gpio_is_set_high(const GPIO_TypeDef *port, const uint32_t pin) {
    ASSERT(pin <= 15u);

    return (port->IDR >> pin) & 1u;
}

[[nodiscard]]
bool gpio_is_set_low(const GPIO_TypeDef *port, const uint32_t pin) {
    ASSERT(pin <= 15u);

    return ((port->IDR >> pin) & 1u) == 0u;
}