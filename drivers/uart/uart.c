//
// Created by ateco on 29/11/2026.
//

#include "uart.h"

#include <stddef.h>
#include <stdint.h>

#include "common.h"

#define RESULT_OK(op) ((Uart_Result_t){ .operation = (op) })
#define RESULT_FAILED(op, failed_status, detail) \
    ((Uart_Result_t){ .status = (failed_status), .operation = (op), .code = (uint32_t)(detail), .line = __LINE__ })

void uart_reset(Uart_t *uart) {
    uart->regs->CR1 = 0u;
    uart->regs->CR2 = 0u;
    uart->regs->CR3 = 0u;
    uart->regs->BRR = 0u;
}

Uart_Result_t uart_init(Uart_t *out, USART_TypeDef *regs, const UART_CONFIG *config, const uint32_t pclk_hz) {

    if (out == nullptr || regs == nullptr || config == nullptr) {
        return RESULT_FAILED(UART_OP_INIT, UART_ERR_NULL, 0u);
    }

    const uint32_t brr = uart_calc_brr(pclk_hz, config->baud_rate);

    if (brr == 0) {
        return RESULT_FAILED(UART_OP_INIT, UART_ERR_BRR, 0u);
    }

    regs->CR2 = 0;
    regs->CR3 = 0;

    regs->BRR = brr;
    regs->CR1 = USART_CR1_UE_Msk | USART_CR1_TE_Msk | USART_CR1_RE_Msk;

    out->regs = regs;
    out->config = *config;
    out->pclk_hz = pclk_hz;

    return RESULT_OK(UART_OP_INIT);
}

Uart_Result_t uart_write_byte_sync(Uart_t *handle, const uint8_t byte) {

    if (handle == nullptr || handle->regs == nullptr) {
        return RESULT_FAILED(UART_OP_WRITE, UART_ERR_NULL, 0u);
    }

    USART_TypeDef *uart = handle->regs;

    if ((uart->CR1 & USART_CR1_UE_Msk) != USART_CR1_UE_Msk) {
        return RESULT_FAILED(UART_OP_WRITE, UART_ERR_NOT_ENABLED, uart->SR);
    }
    if ((uart->CR1 & USART_CR1_TE_Msk) != USART_CR1_TE_Msk) {
        return RESULT_FAILED(UART_OP_WRITE, UART_ERR_NOT_ENABLED, uart->SR);
    }

    const bool result = common_wait_for(&uart->SR, USART_SR_TXE_Msk, USART_SR_TXE_Msk, COMMON_WAIT_DEFAULT);

    if (!result) {
        return RESULT_FAILED(UART_OP_WRITE, UART_ERR_TIMEOUT, uart->SR);
    }

    uart->DR = byte;

    return RESULT_OK(UART_OP_WRITE);
}


Uart_Result_t uart_read_byte_sync(Uart_t *handle, uint8_t *out) {

    if (handle == nullptr || handle->regs == nullptr || out == nullptr) {
        return RESULT_FAILED(UART_OP_READ, UART_ERR_NULL, 0u);
    }

    USART_TypeDef *uart = handle->regs;

    if ((uart->CR1 & USART_CR1_UE_Msk) != USART_CR1_UE_Msk) {
        return RESULT_FAILED(UART_OP_READ, UART_ERR_NOT_ENABLED, uart->SR);
    }

    if ((uart->CR1 & USART_CR1_RE_Msk) != USART_CR1_RE_Msk) {
        return RESULT_FAILED(UART_OP_READ, UART_ERR_NOT_ENABLED, uart->SR);
    }

    const bool arrived = common_wait_for(&uart->SR, USART_SR_RXNE_Msk, USART_SR_RXNE_Msk, COMMON_WAIT_DEFAULT);

    if (!arrived) {
        return RESULT_FAILED(UART_OP_READ, UART_ERR_TIMEOUT, uart->SR);
    }

    const uint32_t sr = uart->SR;
    const uint32_t value = uart->DR;

    if ((sr & USART_SR_FE_Msk) == USART_SR_FE_Msk) {
        return RESULT_FAILED(UART_OP_READ, UART_ERR_FRAMING, sr);
    }

    if ((sr & USART_SR_PE_Msk) == USART_SR_PE_Msk) {
        return RESULT_FAILED(UART_OP_READ, UART_ERR_PARITY, sr);
    }

    if ((sr & USART_SR_ORE_Msk) == USART_SR_ORE_Msk) {
        return RESULT_FAILED(UART_OP_READ, UART_ERR_OVERRUN, sr);
    }

    if ((sr & USART_SR_NE_Msk) == USART_SR_NE_Msk) {
        return RESULT_FAILED(UART_OP_READ, UART_ERR_NOISE, sr);
    }

    *out = (uint8_t)(value & 0xFFu);

    return RESULT_OK(UART_OP_READ);
}


uint32_t uart_calc_brr(const uint32_t f_clk, const uint32_t baud) {

    if (baud == 0) {
        return 0;
    }

    uint32_t q = f_clk / baud;
    const uint32_t r = f_clk % baud;

    if (r >= baud - r) {
        q++;
    }

    // quotient q, cannot be lower than 16 and bigger than 2^16
    if (q < 16 || q > 0xFFFF) {
        return 0;
    }

    return q;
}


uint32_t uart_flags(const Uart_t *uart) {
    return uart->regs->SR;
}

uint8_t uart_read_data(Uart_t *uart) {
    return (uint8_t)(uart->regs->DR & 0xFFu);
}

void uart_write_data(Uart_t *uart, const uint8_t byte) {
    uart->regs->DR = byte;
}

void uart_irq_enable(Uart_t *uart, const UART_IRQ irq) {
    uart->regs->CR1 |= (uint32_t)irq;
}

void uart_irq_disable(Uart_t *uart, const UART_IRQ irq) {
    uart->regs->CR1 &= ~(uint32_t)irq;
}

bool uart_irq_enabled(const Uart_t *uart, const UART_IRQ irq) {
    return (uart->regs->CR1 & (uint32_t)irq) == (uint32_t)irq;
}

// What CR3 gets for a set of requests: the requests themselves, and EIE together with RX.
[[nodiscard]]
static uint32_t dma_cr3_bits(const UART_DMA requests) {
    const uint32_t bits = (uint32_t)requests & (UART_DMA_RX | UART_DMA_TX);

    return (bits & UART_DMA_RX) != 0u ? (bits | USART_CR3_EIE_Msk) : bits;
}

void uart_dma_enable(Uart_t *uart, const UART_DMA requests) {
    uart->regs->CR3 |= dma_cr3_bits(requests);
}

void uart_dma_disable(Uart_t *uart, const UART_DMA requests) {
    uart->regs->CR3 &= ~dma_cr3_bits(requests);
}

uintptr_t uart_data_address(const Uart_t *uart) {
    return (uintptr_t)&uart->regs->DR;
}

Uart_Result_t uart_wait_tx_complete(const Uart_t *uart, const uint32_t countdown) {

    if (!common_wait_for(&uart->regs->SR, USART_SR_TC_Msk, USART_SR_TC_Msk, countdown)) {
        return RESULT_FAILED(UART_OP_WAIT_TC, UART_ERR_TIMEOUT, uart->regs->SR);
    }

    return RESULT_OK(UART_OP_WAIT_TC);
}
