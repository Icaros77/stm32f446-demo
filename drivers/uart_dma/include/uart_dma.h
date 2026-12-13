//
// Created by ateco on 14/12/2026.
//

#ifndef BLINK_UART_DMA_H
#define BLINK_UART_DMA_H

#include <stdbool.h>
#include <stdint.h>

#include "dma.h"
#include "uart.h"

// A UART paired with the DMA streams that feed it. The two drivers below know nothing of each
// other: uart knows how to ask for DMA requests, dma knows how to move bytes, and this is where
// they meet, in the order that works. Receiving is a circular transfer into a buffer the caller
// owns (a stream set up peripheral to memory and circular), sending is one transfer at a time
// (memory to peripheral, normal). Either direction may be left out and stay on interrupts.
//
// Which streams, which channel and which NVIC line is board; what the bytes are for (rings,
// counters, read and write) is serial.

typedef enum : uint8_t {
    UART_DMA_OK = 0u,
    UART_DMA_ERR_NULL,
    UART_DMA_ERR_NO_STREAM,     // no stream for the direction asked for
    UART_DMA_ERR_CONFIG,        // a stream is not set up for its direction; `code` says which
    UART_DMA_ERR_COUNT,         // a transfer of zero bytes
    UART_DMA_ERR_BUSY,          // the stream is still running
    UART_DMA_ERR_DMA,           // the dma driver refused; `code` is its status
} UART_DMA_STATUS;

typedef enum : uint8_t {
    UART_DMA_OP_INIT = 0u,
    UART_DMA_OP_RX_START,
    UART_DMA_OP_TX_START,
    UART_DMA_OP_STOP,
} UART_DMA_OP;

// status: the outcome. When it is not UART_DMA_OK:
//   operation  which operation failed
//   code       UART_DMA_ERR_CONFIG: UART_DMA_RX or UART_DMA_TX, the stream that does not suit
//              UART_DMA_ERR_DMA: the DMA_STATUS the dma driver answered
//              0 otherwise
//   line       where in uart_dma.c it was decided
// `source` is left to the layer above, which knows what to call this driver in a log.
typedef struct {
    UART_DMA_STATUS status;
    UART_DMA_OP operation;
    uint32_t source;
    uint32_t code;
    uint32_t line;
} Uart_Dma_Result_t;

typedef struct {
    Uart_t *uart;
    Dma_t *rx;              // nullptr: receiving does not use DMA
    Dma_t *tx;              // nullptr: sending does not use DMA
    uint16_t rx_size;       // the size of the receive buffer, as given to uart_dma_rx_start
} Uart_Dma_t;

// Pairs `uart` with its streams and checks each one suits its job: `rx` peripheral to memory and
// circular, `tx` memory to peripheral and not circular (UART_DMA_ERR_CONFIG otherwise). At least
// one of them has to be there. Starts nothing and touches no register; `out` is only written on
// UART_DMA_OK.
[[nodiscard]]
Uart_Dma_Result_t uart_dma_init(Uart_Dma_t *out, Uart_t *uart, Dma_t *rx, Dma_t *tx);

// Starts receiving into `buffer`, `size` bytes, wrapping around at the end. Empties the
// receiver first (a byte left in the data register would be taken as the first of the buffer),
// then starts the stream, then lets the UART raise its requests. UART_DMA_ERR_BUSY if the stream
// is already running; the receiver is not touched then.
[[nodiscard]]
Uart_Dma_Result_t uart_dma_rx_start(Uart_Dma_t *dma, uint8_t *buffer, uint16_t size);

// Where the next received byte will go: an index into the buffer, 0 .. size - 1. Everything
// before it, since the last time the reader looked, is new. 0 when receiving was not started.
[[nodiscard]]
uint16_t uart_dma_rx_head(const Uart_Dma_t *dma);

// Sends `len` bytes from `data`, which have to stay as they are until uart_dma_tx_busy() is
// false. One transfer at a time: UART_DMA_ERR_BUSY while the last one is running.
[[nodiscard]]
Uart_Dma_Result_t uart_dma_tx_start(Uart_Dma_t *dma, const uint8_t *data, uint16_t len);

// Is a transfer still running? That is the stream: the last byte may still be in the UART's
// shift register. uart_wait_tx_complete() waits for that.
[[nodiscard]]
bool uart_dma_tx_busy(const Uart_Dma_t *dma);

// Stops what is running, each direction in the order stream first, UART requests second (the
// other way round, the UART would ask a stream that is gone). A stream that does not stop
// (UART_DMA_ERR_DMA, code DMA_ERR_TIMEOUT) leaves its own requests on and the rest not done.
[[nodiscard]]
Uart_Dma_Result_t uart_dma_stop(Uart_Dma_t *dma);

#endif //BLINK_UART_DMA_H
