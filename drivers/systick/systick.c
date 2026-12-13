//
// Created by ateco on 23/11/2026.
//

#include "systick.h"

#include "stddef.h"

static volatile uint32_t ms_ticks;

uint32_t systick_get_ticks(void) {
    return ms_ticks;
}

[[nodiscard]]
SYSTICK_STATUS systick_init(SysTick_Type *sys, uint32_t clock) {

    if (sys == nullptr) {
        return SYSTICK_ERR_ARG;
    }

    if (clock < 1000u) {
        return SYSTICK_ERR_ARG;
    }

    uint32_t reload = clock / 1000u - 1u;

    if (reload > SysTick_LOAD_RELOAD_Msk) {
        return SYSTICK_ERR_ARG;
    }

    sys->LOAD = reload;
    sys->VAL = 0;
    sys->CTRL =
        SysTick_CTRL_CLKSOURCE_Msk
        | SysTick_CTRL_TICKINT_Msk
        | SysTick_CTRL_ENABLE_Msk
    ;

    return SYSTICK_OK;
}

void systick_delay_ms(uint32_t ms) {
    uint32_t start = ms_ticks;

    while (ms_ticks - start < ms) {}
}

void SysTick_Handler(void) {
    ms_ticks++;
}