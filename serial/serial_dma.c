//
// The DMA mode of serial: the receive stream writes into a circular buffer that is the receive
// ring, the transmit stream sends contiguous pieces of the transmit ring.
//

#include "serial.h"
#include "serial_internal.h"

constexpr uint32_t MAX_RING = 32768u;       // the stream's count register is 16 bits

[[nodiscard]]
static bool size_is_valid(const uint32_t size) {
    return size >= 2u && size <= MAX_RING && (size & (size - 1u)) == 0u;
}

Serial_Result_t serial_init_dma(
    Serial_t *serial,
    Uart_Dma_t *dma,
    uint8_t *rx_storage,
    const uint32_t rx_size,
    uint8_t *tx_storage,
    const uint32_t tx_size
) {

    if (serial == nullptr || dma == nullptr || dma->uart == nullptr
        || rx_storage == nullptr || tx_storage == nullptr) {
        return RESULT_FAILED(SERIAL_OP_INIT, SERIAL_ERR_NULL, 0u);
    }

    if (dma->rx == nullptr || dma->tx == nullptr) {
        return RESULT_FAILED(SERIAL_OP_INIT, SERIAL_ERR_DMA, 0u);
    }

    if (!size_is_valid(rx_size) || !size_is_valid(tx_size) || !ring_buffer_init(&serial->tx, tx_storage, tx_size)) {
        return RESULT_FAILED(SERIAL_OP_INIT, SERIAL_ERR_STORAGE, 0u);
    }

    serial->uart = dma->uart;
    serial->mode = SERIAL_MODE_DMA;
    serial->stats = (Serial_Stats_t){0};

    serial->dma.pair = dma;
    serial->dma.rx_buffer = rx_storage;
    serial->dma.tx_piece = 0u;
    atomic_flag_clear(&serial->dma.tx_active);

    // the ring counts from 0 and the stream starts at the first byte: the ring is bound first
    auto const watched = dma_ring_init(&serial->dma.rx_ring, dma->rx, rx_size);

    if (watched.status != DMA_RING_OK) {
        return RESULT_FAILED(SERIAL_OP_INIT, SERIAL_ERR_DMA, watched.code);
    }

    // everything above is in place before the stream can raise its first interrupt
    auto const started = uart_dma_rx_start(dma, rx_storage, (uint16_t)rx_size);

    if (started.status != UART_DMA_OK) {
        return RESULT_FAILED(SERIAL_OP_INIT, SERIAL_ERR_DMA, started.status);
    }

    return RESULT_OK(SERIAL_OP_INIT);
}

/* ---- receive --------------------------------------------------------- */

void serial_dma_rx_irq(Serial_t *serial) {

    if (serial->mode != SERIAL_MODE_DMA) {
        return;
    }

    const uint32_t flags = dma_ring_irq(&serial->dma.rx_ring);

    if ((flags & DMA_FLAG_TRANSFER_ERROR) != 0u) {
        serial->stats.dma_errors++;
    }
}

size_t serial_dma_read(Serial_t *serial, uint8_t *buf, const size_t len) {

    Dma_Ring *ring = &serial->dma.rx_ring;
    size_t n = 0u;

    // up to two runs: the one that ends at the end of the buffer, and the one after the wrap
    while (n < len) {
        uint32_t start;
        const uint32_t run = dma_ring_peek(ring, &start);

        if (run == 0u) {
            break;
        }

        const uint32_t take = run < len - n ? run : (uint32_t)(len - n);

        for (uint32_t i = 0u; i < take; i++) {
            buf[n + i] = serial->dma.rx_buffer[start + i];
        }

        if (!dma_ring_consume(ring, take)) {
            break;
        }

        n += take;
    }

    return n;
}

/* ---- transmit -------------------------------------------------------- */

// Starts the next piece of the transmit ring, or lets go when it is empty. Only whoever holds
// tx_active calls this.
static void tx_next_piece(Serial_t *serial) {

    for (;;) {
        const uint8_t *run = nullptr;
        const uint32_t len = ring_buffer_peek(&serial->tx, &run);

        if (len != 0u) {
            auto const started = uart_dma_tx_start(serial->dma.pair, run, (uint16_t)len);

            if (started.status == UART_DMA_OK) {
                serial->dma.tx_piece = len;
                return;
            }

            // the bytes stay in the ring, the next write tries again
            serial->stats.dma_errors++;
        }

        atomic_flag_clear_explicit(&serial->dma.tx_active, memory_order_release);

        if (len != 0u) {
            return;             // a start that failed: the next write tries again
        }

        // The ring was empty at the peek. serial_write may have queued bytes since, seen
        // tx_active still set and left: look again, and take the flag back if there is something
        if (ring_buffer_count(&serial->tx) == 0u
            || atomic_flag_test_and_set_explicit(&serial->dma.tx_active, memory_order_acquire)) {
            return;
        }
    }
}

size_t serial_dma_write(Serial_t *serial, const uint8_t *data, const size_t len) {

    size_t n = 0u;

    while (n < len && ring_buffer_push(&serial->tx, data[n])) {
        n++;
    }

    if (n > 0u && !atomic_flag_test_and_set_explicit(&serial->dma.tx_active, memory_order_acquire)) {
        tx_next_piece(serial);
    }

    return n;
}

void serial_dma_tx_irq(Serial_t *serial) {

    if (serial->mode != SERIAL_MODE_DMA) {
        return;
    }

    Dma_t *stream = serial->dma.pair->tx;
    const uint32_t flags = dma_flags(stream);

    if ((flags & DMA_FLAG_TRANSFER_ERROR) != 0u) {
        serial->stats.dma_errors++;
    }

    dma_flags_clear(stream, flags);

    // the piece is over, finished or not: either way its bytes are not sent again
    if ((flags & (DMA_FLAG_TRANSFER_COMPLETE | DMA_FLAG_TRANSFER_ERROR)) == 0u) {
        return;
    }

    (void)ring_buffer_consume(&serial->tx, serial->dma.tx_piece);
    serial->dma.tx_piece = 0u;
    tx_next_piece(serial);
}

/* ---- errors ---------------------------------------------------------- */

void serial_dma_uart_irq(Serial_t *serial) {

    const uint32_t flags = uart_flags(serial->uart);
    constexpr uint32_t errors = UART_FLAG_ORE | UART_FLAG_FE | UART_FLAG_NF | UART_FLAG_PE;

    if ((flags & errors) == 0u) {
        return;
    }

    if ((flags & UART_FLAG_ORE) != 0u) { serial->stats.overruns++; }
    if ((flags & UART_FLAG_FE) != 0u) { serial->stats.framing++; }
    if ((flags & UART_FLAG_NF) != 0u) { serial->stats.noise++; }
    if ((flags & UART_FLAG_PE) != 0u) { serial->stats.parity++; }

    // the flags clear by reading SR (done above) and then DR. The stream normally has the byte
    // already; in the rare case it has not, this read takes it and the byte is lost
    (void)uart_read_data(serial->uart);
}
