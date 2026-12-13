//
// Created by ateco on 05/12/2026.
//

#include "bootloader.h"

#include "stm32f4xx.h"


[[noreturn]]
void bootloader_jump(const Image_Entry entry) {

    SysTick->CTRL = 0;
    SysTick->LOAD = 0;
    SysTick->VAL = 0;

    for (size_t i = 0; i < 8; i++) {
        NVIC->ICER[i] = 0xFFFFFFFFu;
        NVIC->ICPR[i] = 0xFFFFFFFFu;
    }

    __asm volatile (
        "msr msp, %0  \n"
        "bx %1        \n"
        :: "r"(entry.sp.value), "r"(entry.rv.value)
    );

    __builtin_unreachable();
}