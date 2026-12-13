//
// Created by ateco on 29/11/2026.
//

#ifndef BLINK_UART_H
#define BLINK_UART_H

#include <stdint.h>
#include <stdbool.h>

#include "stm32f4xx.h"


typedef enum : uint8_t {
    UART_OK = 0u,
    UART_ERR_NULL,
    UART_ERR_BRR,           // the baud rate cannot be made from this clock
    UART_ERR_NOT_ENABLED,   // UE, and TE or RE, are not set
    UART_ERR_TIMEOUT,
    UART_ERR_OVERRUN,
    UART_ERR_PARITY,
    UART_ERR_NOISE,
    UART_ERR_FRAMING,
} UART_STATUS;

typedef enum : uint8_t {
    UART_OP_INIT = 0u,
    UART_OP_WRITE,
    UART_OP_READ,
    UART_OP_WAIT_TC,
} UART_OP;

// What a uart operation did. `status` is the outcome. When it is not UART_OK:
//   operation  which operation failed
//   code       the SR at the moment of the failure (0 when the registers were never looked at)
//   line       where in uart.c it was decided
// `source` is left to the layer above, which knows what to call this driver in a log.
typedef struct {
    UART_STATUS status;
    UART_OP operation;
    uint32_t source;
    uint32_t code;
    uint32_t line;
} Uart_Result_t;

typedef struct {
    uint32_t baud_rate;
} UART_CONFIG;

// The status flags of SR, under our own names. uart_flags() returns a mask of them.
typedef enum : uint32_t {
    UART_FLAG_PE = USART_SR_PE_Msk,
    UART_FLAG_FE = USART_SR_FE_Msk,
    UART_FLAG_NF = USART_SR_NE_Msk,
    UART_FLAG_ORE = USART_SR_ORE_Msk,
    UART_FLAG_RXNE = USART_SR_RXNE_Msk,
    UART_FLAG_TC = USART_SR_TC_Msk,
    UART_FLAG_TXE = USART_SR_TXE_Msk,
} UART_FLAG;

// The interrupt enables of CR1.
typedef enum : uint32_t {
    UART_IRQ_RXNE = USART_CR1_RXNEIE_Msk,
    UART_IRQ_TXE = USART_CR1_TXEIE_Msk,
    UART_IRQ_TC = USART_CR1_TCIE_Msk,
} UART_IRQ;

// The DMA requests of CR3: with one set, the USART asks a DMA stream for the byte (RX) or for
// the next one to send (TX) instead of raising RXNE / TXE for the CPU.
typedef enum : uint32_t {
    UART_DMA_RX = USART_CR3_DMAR_Msk,
    UART_DMA_TX = USART_CR3_DMAT_Msk,
} UART_DMA;

// Register level only: which USART, how it was configured. No buffers, no counters.
typedef struct {
    USART_TypeDef *regs;
    UART_CONFIG config;
    uint32_t pclk_hz;       // the clock the baud rate divider was computed from
} Uart_t;

// Starts the USART (UE, TE, RE, one stop bit, no interrupts). `out` is only written on UART_OK.
[[nodiscard]]
Uart_Result_t uart_init(Uart_t *out, USART_TypeDef *regs, const UART_CONFIG *config, uint32_t pclk_hz);

// Back to the state after reset: everything off.
void uart_reset(Uart_t *uart);

// Blocking, polls with a timeout.
[[nodiscard]]
Uart_Result_t uart_write_byte_sync(Uart_t *uart, uint8_t byte);

// `out` is only written on UART_OK: a damaged byte is not handed over.
[[nodiscard]]
Uart_Result_t uart_read_byte_sync(Uart_t *uart, uint8_t *out);

// ---- what an interrupt service routine needs ----

// One read of SR, as a mask of UART_FLAG.
[[nodiscard]]
uint32_t uart_flags(const Uart_t *uart);

// Reads DR: together with an SR read before it, this clears the error flags on the chip.
[[nodiscard]]
uint8_t uart_read_data(Uart_t *uart);

void uart_write_data(Uart_t *uart, uint8_t byte);

void uart_irq_enable(Uart_t *uart, UART_IRQ irq);
void uart_irq_disable(Uart_t *uart, UART_IRQ irq);

[[nodiscard]]
bool uart_irq_enabled(const Uart_t *uart, UART_IRQ irq);

// ---- what a DMA stream needs ----

// Turns on the DMA requests in `requests` (a set of UART_DMA) and leaves the rest of CR3 alone.
//
// Asking for UART_DMA_RX also sets EIE. With DMA reading the data register, the error flags
// (framing, noise, overrun) raise no interrupt on their own any more: only EIE brings it back,
// and without it the error counters of whoever listens stay at zero while the line is noisy.
// So EIE is part of receiving by DMA, and uart_dma_disable(UART_DMA_RX) takes it away again.
// Bits that are not a UART_DMA request are ignored.
void uart_dma_enable(Uart_t *uart, UART_DMA requests);

// Turns off the DMA requests in `requests`, and with RX the error interrupt that came with it.
void uart_dma_disable(Uart_t *uart, UART_DMA requests);

// The address of the data register: the peripheral address a DMA stream moves bytes to and from.
[[nodiscard]]
uintptr_t uart_data_address(const Uart_t *uart);

// Waits until the last byte has left the shift register (TC). UART_ERR_TIMEOUT otherwise.
[[nodiscard]]
Uart_Result_t uart_wait_tx_complete(const Uart_t *uart, uint32_t countdown);

[[nodiscard]]
uint32_t uart_calc_brr(uint32_t f_clk, uint32_t baud);

#define UART2_CONFIG_WITH_BAUD_RATE(baud) ((UART_CONFIG) { \
    .baud_rate = (baud) \
})

#endif //BLINK_UART_H
