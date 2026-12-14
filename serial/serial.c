#include "serial.h"
#include "serial_internal.h"

Serial_Result_t serial_init(
    Serial_t *serial,
    Uart_t *uart,
    uint8_t *rx_storage,
    const uint32_t rx_size,
    uint8_t *tx_storage,
    const uint32_t tx_size
) {

    if (serial == nullptr || uart == nullptr || rx_storage == nullptr || tx_storage == nullptr) {
        return RESULT_FAILED(SERIAL_OP_INIT, SERIAL_ERR_NULL, 0u);
    }

    if (!ring_buffer_init(&serial->rx, rx_storage, rx_size)
        || !ring_buffer_init(&serial->tx, tx_storage, tx_size)) {
        return RESULT_FAILED(SERIAL_OP_INIT, SERIAL_ERR_STORAGE, 0u);
    }

    serial->uart = uart;
    serial->mode = SERIAL_MODE_INTERRUPT;
    serial->stats.dropped = 0u;
    serial->stats.overruns = 0u;
    serial->stats.framing = 0u;
    serial->stats.noise = 0u;
    serial->stats.parity = 0u;
    serial->stats.dma_errors = 0u;

    uart_irq_enable(uart, UART_IRQ_RXNE);

    return RESULT_OK(SERIAL_OP_INIT);
}

static void rx_service(Serial_t *serial, const uint32_t flags) {

    if ((flags & (UART_FLAG_RXNE | UART_FLAG_ORE)) == 0) {
        return;
    }

    bool failed = false;

    // reading DR is what clears the error flags on the chip, so it happens in every case
    const uint8_t data = uart_read_data(serial->uart);

    if ((flags & UART_FLAG_ORE) == UART_FLAG_ORE) {
        serial->stats.overruns++;
        failed = true;
    }

    if ((flags & UART_FLAG_FE) == UART_FLAG_FE) {
        serial->stats.framing++;
        failed = true;
    }

    if ((flags & UART_FLAG_NF) == UART_FLAG_NF) {
        serial->stats.noise++;
        failed = true;
    }

    if ((flags & UART_FLAG_PE) == UART_FLAG_PE) {
        serial->stats.parity++;
        failed = true;
    }

    // an overrun alone has no byte of its own
    if ((flags & UART_FLAG_RXNE) != UART_FLAG_RXNE) {
        return;
    }

    if (failed) {
        return;
    }

    if (!ring_buffer_push(&serial->rx, data)) {
        serial->stats.dropped++;
    }
}

static void tx_service(Serial_t *serial, const uint32_t flags) {

    if ((flags & UART_FLAG_TXE) != UART_FLAG_TXE) {
        return;
    }

    if (!uart_irq_enabled(serial->uart, UART_IRQ_TXE)) {
        return;
    }

    uint8_t byte;

    if (ring_buffer_pop(&serial->tx, &byte)) {
        uart_write_data(serial->uart, byte);
    }

    if (ring_buffer_count(&serial->tx) != 0) {
        return;
    }

    uart_irq_disable(serial->uart, UART_IRQ_TXE);

    // serial_write may have queued a byte and set TXEIE between the check above and the
    // disable, in which case the disable just threw its start away: look again
    if (ring_buffer_count(&serial->tx) != 0) {
        uart_irq_enable(serial->uart, UART_IRQ_TXE);
    }
}

void serial_irq(Serial_t *serial) {

    if (serial->mode == SERIAL_MODE_DMA) {
        serial_dma_uart_irq(serial);
        return;
    }

    const uint32_t flags = uart_flags(serial->uart);
    rx_service(serial, flags);
    tx_service(serial, flags);
}

size_t serial_read(Serial_t *serial, uint8_t *buf, const size_t len) {

    if (serial == nullptr || buf == nullptr) {
        return 0u;
    }

    if (serial->mode == SERIAL_MODE_DMA) {
        return serial_dma_read(serial, buf, len);
    }

    size_t n = 0u;

    while (n < len && ring_buffer_pop(&serial->rx, &buf[n])) {
        n++;
    }

    return n;
}

size_t serial_write(Serial_t *serial, const uint8_t *data, const size_t len) {

    if (serial == nullptr || data == nullptr) {
        return 0u;
    }

    if (serial->mode == SERIAL_MODE_DMA) {
        return serial_dma_write(serial, data, len);
    }

    size_t n = 0u;

    while (n < len && ring_buffer_push(&serial->tx, data[n])) {
        n++;
    }

    if (n > 0u) {
        uart_irq_enable(serial->uart, UART_IRQ_TXE);
    }

    return n;
}

Serial_Stats_t serial_stats(const Serial_t *serial) {

    return (Serial_Stats_t){
        .dropped = serial->mode == SERIAL_MODE_DMA ? dma_ring_dropped(&serial->dma.rx_ring) : serial->stats.dropped,
        .overruns = serial->stats.overruns,
        .framing = serial->stats.framing,
        .noise = serial->stats.noise,
        .parity = serial->stats.parity,
        .dma_errors = serial->stats.dma_errors,
    };
}

Serial_Result_t serial_flush(Serial_t *serial, const uint32_t countdown) {

    if (serial == nullptr) {
        return RESULT_FAILED(SERIAL_OP_FLUSH, SERIAL_ERR_NULL, 0u);
    }

    // the interrupt (or, in DMA mode, the end of the last transfer) empties the ring ...
    uint32_t remaining = countdown;

    while (ring_buffer_count(&serial->tx) != 0) {
        if (remaining-- == 0) {
            return RESULT_FAILED(SERIAL_OP_FLUSH, SERIAL_ERR_TIMEOUT, 0u);
        }
    }

    // ... and the last byte is on the wire once the UART's TC is set
    auto const uart_result = uart_wait_tx_complete(serial->uart, countdown);

    if (uart_result.status != UART_OK) {
        return RESULT_FAILED(SERIAL_OP_FLUSH, SERIAL_ERR_TIMEOUT, uart_result.code);
    }

    return RESULT_OK(SERIAL_OP_FLUSH);
}
