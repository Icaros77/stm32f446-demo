//
// Created by ateco on 14/12/2026.
//

#include "board_usart2_dma.h"
#include "board_dma1.h"
#include "board_internal.h"

constexpr uint8_t RX_STREAM = 5u;
constexpr uint8_t TX_STREAM = 6u;
constexpr uint8_t USART2_CHANNEL = 4u;

// Half and full: the reader counts the laps of the circular buffer with them
constexpr uint32_t RX_IRQS = DMA_IRQ_HALF_TRANSFER | DMA_IRQ_TRANSFER_COMPLETE | DMA_IRQ_TRANSFER_ERROR;
constexpr uint32_t TX_IRQS = DMA_IRQ_TRANSFER_COMPLETE | DMA_IRQ_TRANSFER_ERROR;

static const Dma_Config rx_config = {
    .channel = USART2_CHANNEL,
    .direction = DMA_DIR_PERIPHERAL_TO_MEMORY,
    .circular = true,
    .priority = DMA_PRIORITY_HIGH,          // a byte the stream is late for is lost
    .irq = RX_IRQS,
};

static const Dma_Config tx_config = {
    .channel = USART2_CHANNEL,
    .direction = DMA_DIR_MEMORY_TO_PERIPHERAL,
    .circular = false,
    .priority = DMA_PRIORITY_MEDIUM,
    .irq = TX_IRQS,
};

Board_Result_t board_usart2_dma_init(Uart_Dma_t *out, Uart_t *uart, Dma_t *rx, Dma_t *tx) {

    if (out == nullptr || uart == nullptr || (rx == nullptr && tx == nullptr)) {
        return RESULT_FAILED(BOARD_ERR_USART2_DMA, 0u);
    }

    if (rx != nullptr) {
        auto const taken_rx = board_dma1_stream_init(rx, RX_STREAM, &rx_config);

        if (taken_rx.status != BOARD_OK) {
            return taken_rx;
        }
    }

    if (tx != nullptr) {
        auto const taken_tx = board_dma1_stream_init(tx, TX_STREAM, &tx_config);

        if (taken_tx.status != BOARD_OK) {
            // only what this call took: a stream somebody else holds is not ours to give back
            board_usart2_dma_release(&(Uart_Dma_t){ .rx = rx });
            return taken_tx;
        }
    }

    auto const paired = uart_dma_init(out, uart, rx, tx);

    if (paired.status != UART_DMA_OK) {
        board_usart2_dma_release(&(Uart_Dma_t){ .rx = rx, .tx = tx });
        return RESULT_FAILED(BOARD_ERR_USART2_DMA, paired.status);
    }

    return RESULT_OK();
}

void board_usart2_dma_release(const Uart_Dma_t *pair) {

    if (pair == nullptr) {
        return;
    }

    if (pair->rx != nullptr) {
        board_dma1_stream_release(RX_STREAM);
    }

    if (pair->tx != nullptr) {
        board_dma1_stream_release(TX_STREAM);
    }
}
