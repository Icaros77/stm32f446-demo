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

// Every stream of both DMA controllers: board_dma1 and board_dma2 can enable the line of any of them,
// so each one has to have a real slot to land in (and a binary defines the handler it needs).
void DMA1_Stream0_IRQHandler(void)__attribute__((weak, alias("Default_Handler")));
void DMA1_Stream1_IRQHandler(void)__attribute__((weak, alias("Default_Handler")));
void DMA1_Stream2_IRQHandler(void)__attribute__((weak, alias("Default_Handler")));
void DMA1_Stream3_IRQHandler(void)__attribute__((weak, alias("Default_Handler")));
void DMA1_Stream4_IRQHandler(void)__attribute__((weak, alias("Default_Handler")));
void DMA1_Stream5_IRQHandler(void)__attribute__((weak, alias("Default_Handler")));
void DMA1_Stream6_IRQHandler(void)__attribute__((weak, alias("Default_Handler")));
void DMA1_Stream7_IRQHandler(void)__attribute__((weak, alias("Default_Handler")));
void DMA2_Stream0_IRQHandler(void)__attribute__((weak, alias("Default_Handler")));
void DMA2_Stream1_IRQHandler(void)__attribute__((weak, alias("Default_Handler")));
void DMA2_Stream2_IRQHandler(void)__attribute__((weak, alias("Default_Handler")));
void DMA2_Stream3_IRQHandler(void)__attribute__((weak, alias("Default_Handler")));
void DMA2_Stream4_IRQHandler(void)__attribute__((weak, alias("Default_Handler")));
void DMA2_Stream5_IRQHandler(void)__attribute__((weak, alias("Default_Handler")));
void DMA2_Stream6_IRQHandler(void)__attribute__((weak, alias("Default_Handler")));
void DMA2_Stream7_IRQHandler(void)__attribute__((weak, alias("Default_Handler")));

// The 16 core slots, then one per interrupt line up to the last the chip has. A line that is enabled
// without a slot would fetch its handler from past the end of the table: the whole table has to be
// there, and every slot starts as Default_Handler. The slot of a handler is its place in the
// reference manual's table, which is the IRQn of the CMSIS header plus 16 (the core ones are
// negative, so SysTick at -1 is slot 15): written with the name, never counted by hand.
// tools/check_vector_table.py checks the built object, slot by slot, against that header.
constexpr int CORE_SLOTS = 16;                // signed, like the IRQn of the core exceptions (negative)
constexpr int VECTOR_COUNT = CORE_SLOTS + FMPI2C1_ER_IRQn + 1;

#define SLOT(irq) [CORE_SLOTS + (irq)]

// The defaults come first and the handlers override them, which is the point: -Wextra would warn
// about every one of them.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Woverride-init"

__attribute__((section(".isr_vector"), used))
const void *const vectors[VECTOR_COUNT] = {
    [0 ... VECTOR_COUNT - 1] = Default_Handler,
    [0] = &_estack,
    [1] = Reset_Handler,
    [3] = HardFault_Handler,
    SLOT(MemoryManagement_IRQn) = MemManage_Handler,
    SLOT(BusFault_IRQn) = BusFault_Handler,
    SLOT(UsageFault_IRQn) = UsageFault_Handler,
    SLOT(SysTick_IRQn) = SysTick_Handler,
    SLOT(USART2_IRQn) = USART2_IRQHandler,
    SLOT(DMA1_Stream0_IRQn) = DMA1_Stream0_IRQHandler,
    SLOT(DMA1_Stream1_IRQn) = DMA1_Stream1_IRQHandler,
    SLOT(DMA1_Stream2_IRQn) = DMA1_Stream2_IRQHandler,
    SLOT(DMA1_Stream3_IRQn) = DMA1_Stream3_IRQHandler,
    SLOT(DMA1_Stream4_IRQn) = DMA1_Stream4_IRQHandler,
    SLOT(DMA1_Stream5_IRQn) = DMA1_Stream5_IRQHandler,
    SLOT(DMA1_Stream6_IRQn) = DMA1_Stream6_IRQHandler,
    SLOT(DMA1_Stream7_IRQn) = DMA1_Stream7_IRQHandler,
    SLOT(DMA2_Stream0_IRQn) = DMA2_Stream0_IRQHandler,
    SLOT(DMA2_Stream1_IRQn) = DMA2_Stream1_IRQHandler,
    SLOT(DMA2_Stream2_IRQn) = DMA2_Stream2_IRQHandler,
    SLOT(DMA2_Stream3_IRQn) = DMA2_Stream3_IRQHandler,
    SLOT(DMA2_Stream4_IRQn) = DMA2_Stream4_IRQHandler,
    SLOT(DMA2_Stream5_IRQn) = DMA2_Stream5_IRQHandler,
    SLOT(DMA2_Stream6_IRQn) = DMA2_Stream6_IRQHandler,
    SLOT(DMA2_Stream7_IRQn) = DMA2_Stream7_IRQHandler,
};

#pragma GCC diagnostic pop
