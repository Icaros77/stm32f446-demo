//
// Created by ateco on 08/11/2026.
//


#include <stdint.h>
#include <stm32f4xx.h>

extern uint32_t _vector_base, _estack, _sidata, _sdata, _edata, _sbss, _ebss;

int main(void);

void Reset_Handler(void) {

    SCB->VTOR = (uint32_t)&_vector_base;

    const uint32_t *src = &_sidata;

    for (uint32_t *dst = &_sdata; dst < &_edata; ) {
        *dst++ = *src++;
    }

    for (uint32_t *dst = &_sbss; dst < &_ebss;) {
        *dst++ = 0;
    }

    main();

    for (;;) {}
}

void Default_Handler(void) {
    for (;;) {}
}



void SysTick_Handler(void)__attribute__((weak, alias("Default_Handler")));

void HardFault_Handler(void)__attribute__((weak, alias("Default_Handler")));

void MemManage_Handler(void)__attribute__((weak, alias("Default_Handler")));
void BusFault_Handler(void)__attribute__((weak, alias("Default_Handler")));
void UsageFault_Handler(void)__attribute__((weak, alias("Default_Handler")));

void USART2_IRQHandler(void)__attribute__((weak, alias("Default_Handler")));

__attribute__((section(".isr_vector"), used))
const void *const vectors[] = {
    &_estack,
    Reset_Handler,
    Default_Handler,
    HardFault_Handler,
    MemManage_Handler,
    BusFault_Handler,
    UsageFault_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    SysTick_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    USART2_IRQHandler,
};
