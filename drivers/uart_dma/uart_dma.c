//
// Created by ateco on 14/12/2026.
//

#include "uart_dma.h"

#define RESULT_OK(op) ((Uart_Dma_Result_t){ .operation = (op) })
#define RESULT_FAILED(op, failed_status, detail) ((Uart_Dma_Result_t){ \
    .status = (failed_status), .operation = (op), .code = (uint32_t)(detail), .line = __LINE__ \
})

[[nodiscard]]
static bool rx_stream_suits(const Dma_t *rx) {
    return rx->config.direction == DMA_DIR_PERIPHERAL_TO_MEMORY && rx->config.circular;
}

[[nodiscard]]
static bool tx_stream_suits(const Dma_t *tx) {
    return tx->config.direction == DMA_DIR_MEMORY_TO_PERIPHERAL && !tx->config.circular;
}

Uart_Dma_Result_t uart_dma_init(Uart_Dma_t *out, Uart_t *uart, Dma_t *rx, Dma_t *tx) {

    if (out == nullptr || uart == nullptr) {
        return RESULT_FAILED(UART_DMA_OP_INIT, UART_DMA_ERR_NULL, 0u);
    }

    if (rx == nullptr && tx == nullptr) {
        return RESULT_FAILED(UART_DMA_OP_INIT, UART_DMA_ERR_NO_STREAM, 0u);
    }

    if (rx != nullptr && !rx_stream_suits(rx)) {
        return RESULT_FAILED(UART_DMA_OP_INIT, UART_DMA_ERR_CONFIG, UART_DMA_RX);
    }

    if (tx != nullptr && !tx_stream_suits(tx)) {
        return RESULT_FAILED(UART_DMA_OP_INIT, UART_DMA_ERR_CONFIG, UART_DMA_TX);
    }

    *out = (Uart_Dma_t){ .uart = uart, .rx = rx, .tx = tx, .rx_size = 0u };

    return RESULT_OK(UART_DMA_OP_INIT);
}

Uart_Dma_Result_t uart_dma_rx_start(Uart_Dma_t *dma, uint8_t *buffer, const uint16_t size) {

    if (dma == nullptr || dma->uart == nullptr || buffer == nullptr) {
        return RESULT_FAILED(UART_DMA_OP_RX_START, UART_DMA_ERR_NULL, 0u);
    }

    if (dma->rx == nullptr) {
        return RESULT_FAILED(UART_DMA_OP_RX_START, UART_DMA_ERR_NO_STREAM, 0u);
    }

    if (size == 0u) {
        return RESULT_FAILED(UART_DMA_OP_RX_START, UART_DMA_ERR_COUNT, 0u);
    }

    // checked before the receiver is touched: reading DR under a running stream steals its byte
    if (dma_is_running(dma->rx)) {
        return RESULT_FAILED(UART_DMA_OP_RX_START, UART_DMA_ERR_BUSY, 0u);
    }

    // SR then DR is what clears an overrun, and it empties DR
    (void)uart_flags(dma->uart);
    (void)uart_read_data(dma->uart);

    auto const started = dma_start(dma->rx, uart_data_address(dma->uart), buffer, size);

    if (started.status != DMA_OK) {
        return RESULT_FAILED(UART_DMA_OP_RX_START, UART_DMA_ERR_DMA, started.status);
    }

    uart_dma_enable(dma->uart, UART_DMA_RX);
    dma->rx_size = size;

    return RESULT_OK(UART_DMA_OP_RX_START);
}

uint16_t uart_dma_rx_head(const Uart_Dma_t *dma) {

    if (dma == nullptr || dma->rx == nullptr || dma->rx_size == 0u) {
        return 0u;
    }

    // the count goes down from the size: it is the size when nothing has come in yet
    const uint16_t remaining = dma_remaining(dma->rx);

    if (remaining >= dma->rx_size) {
        return 0u;
    }

    return (uint16_t)((dma->rx_size - remaining) % dma->rx_size);
}

Uart_Dma_Result_t uart_dma_tx_start(Uart_Dma_t *dma, const uint8_t *data, const uint16_t len) {

    if (dma == nullptr || dma->uart == nullptr || data == nullptr) {
        return RESULT_FAILED(UART_DMA_OP_TX_START, UART_DMA_ERR_NULL, 0u);
    }

    if (dma->tx == nullptr) {
        return RESULT_FAILED(UART_DMA_OP_TX_START, UART_DMA_ERR_NO_STREAM, 0u);
    }

    if (len == 0u) {
        return RESULT_FAILED(UART_DMA_OP_TX_START, UART_DMA_ERR_COUNT, 0u);
    }

    if (dma_is_running(dma->tx)) {
        return RESULT_FAILED(UART_DMA_OP_TX_START, UART_DMA_ERR_BUSY, 0u);
    }

    // memory to peripheral: the stream only reads the buffer, dma_start takes a writable one
    auto const started = dma_start(dma->tx, uart_data_address(dma->uart), (uint8_t *)data, len);

    if (started.status != DMA_OK) {
        return RESULT_FAILED(UART_DMA_OP_TX_START, UART_DMA_ERR_DMA, started.status);
    }

    uart_dma_enable(dma->uart, UART_DMA_TX);

    return RESULT_OK(UART_DMA_OP_TX_START);
}

bool uart_dma_tx_busy(const Uart_Dma_t *dma) {
    return dma != nullptr && dma->tx != nullptr && dma_is_running(dma->tx);
}

// One direction down: the stream first, and only when it has stopped, the UART's request for it.
[[nodiscard]]
static Dma_Result_t stop_direction(Uart_t *uart, Dma_t *stream, const UART_DMA request) {
    auto const stopped = dma_stop(stream);

    if (stopped.status == DMA_OK) {
        uart_dma_disable(uart, request);
    }

    return stopped;
}

Uart_Dma_Result_t uart_dma_stop(Uart_Dma_t *dma) {

    if (dma == nullptr || dma->uart == nullptr) {
        return RESULT_FAILED(UART_DMA_OP_STOP, UART_DMA_ERR_NULL, 0u);
    }

    if (dma->rx != nullptr) {
        auto const rx = stop_direction(dma->uart, dma->rx, UART_DMA_RX);

        if (rx.status != DMA_OK) {
            return RESULT_FAILED(UART_DMA_OP_STOP, UART_DMA_ERR_DMA, rx.status);
        }
    }

    if (dma->tx != nullptr) {
        auto const tx = stop_direction(dma->uart, dma->tx, UART_DMA_TX);

        if (tx.status != DMA_OK) {
            return RESULT_FAILED(UART_DMA_OP_STOP, UART_DMA_ERR_DMA, tx.status);
        }
    }

    return RESULT_OK(UART_DMA_OP_STOP);
}
