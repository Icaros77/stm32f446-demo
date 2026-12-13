//
// Created by ateco on 23/11/2026.
//

#ifndef BLINK_SYSTICK_H
#define BLINK_SYSTICK_H

#include <stdint.h>

#include "stm32f4xx.h"

typedef enum {
    SYSTICK_OK = 0,
    SYSTICK_ERR_ARG,
} SYSTICK_STATUS;

[[nodiscard]]
SYSTICK_STATUS systick_init(SysTick_Type *sys, uint32_t clock);
void systick_delay_ms(uint32_t ms);
[[nodiscard]]
uint32_t systick_get_ticks(void);
#endif //BLINK_SYSTICK_H
