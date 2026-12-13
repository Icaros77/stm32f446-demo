//
// A byte stream on top of a UART: two rings, the error counters and the interrupt service
// routine. It knows nothing about registers (that is uart), pins (that is board) or what the
// bytes mean (that is the protocol).
//

#ifndef BLINK_SERIAL_H
#define BLINK_SERIAL_H

#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>

#include "ring_buffer.h"
#include "uart.h"
#include "uart_dma.h"

typedef enum : uint8_t {
    SERIAL_OK = 0u,
    SERIAL_ERR_NULL,
    SERIAL_ERR_STORAGE,     // a ring size that is not a power of two, or zero
    SERIAL_ERR_TIMEOUT,
    SERIAL_ERR_DMA,         // serial_init_dma: a pair without both streams, or the transfer would not start
} SERIAL_STATUS;

typedef enum : uint8_t {
    SERIAL_OP_INIT = 0u,
    SERIAL_OP_FLUSH,
} SERIAL_OP;

// status: the outcome. When it is not SERIAL_OK:
//   operation  which operation failed
//   code       the uart's own code (the SR for a flush that timed out), 0 when it never got that far
//   line       where in serial.c it was decided
// `source` is left to the layer above, which knows what to call this module in a log.
typedef struct {
    SERIAL_STATUS status;
    SERIAL_OP operation;
    uint32_t source;
    uint32_t code;
    uint32_t line;
} Serial_Result_t;

// What the receive side has seen go wrong since serial_init.
typedef struct {
    uint32_t dropped;       // bytes lost to a receive ring that was full: the newest ones in
                            // interrupt mode, the oldest ones (overwritten) in DMA mode
    uint32_t overruns;
    uint32_t framing;
    uint32_t noise;
    uint32_t parity;
    uint32_t dma_errors;    // DMA mode: a stream reported a transfer error
} Serial_Stats_t;

// How the bytes get between the UART and the rings: the interrupt moves each one (serial_init),
// or a DMA stream moves them and the interrupt only counts what went wrong (serial_init_dma).
// The public functions are the same for both.
typedef enum : uint8_t {
    SERIAL_MODE_INTERRUPT = 0u,
    SERIAL_MODE_DMA,
} SERIAL_MODE;

// What only the DMA mode needs. Not used (and not set) in interrupt mode.
typedef struct {
    Uart_Dma_t *pair;               // the UART with its two streams
    uint8_t *rx_buffer;             // the circular buffer the receive stream fills
    uint32_t rx_size;               // a power of two, 2 .. 32768
    uint32_t rx_consumed;           // how many bytes serial_read has taken in all (free-running)
    _Atomic uint32_t rx_floor;      // how many bytes the stream has certainly written, in whole
                                    // halves of the buffer: the stream interrupt adds to it
    uint32_t tx_piece;              // the length of the transfer that is running
    atomic_flag tx_active;          // set while a transfer runs: whoever sets it starts the next
} Serial_Dma_t;

typedef struct {
    Uart_t *uart;                   // always set, in both modes
    SERIAL_MODE mode;
    Ring_Buffer rx;                 // interrupt mode only: in DMA mode the stream's buffer is the ring
    Ring_Buffer tx;
    Serial_Dma_t dma;
    volatile Serial_Stats_t stats;
} Serial_t;

// The storage belongs to the caller and has to outlive the Serial_t. Both sizes have to be a
// power of two. Starts the receive interrupt (RXNEIE); the transmit interrupt stays off until
// there is something to send. `serial` is only valid when the result is SERIAL_OK.
[[nodiscard]]
Serial_Result_t serial_init(
    Serial_t *serial,
    Uart_t *uart,
    uint8_t *rx_storage,
    uint32_t rx_size,
    uint8_t *tx_storage,
    uint32_t tx_size
);

// The same, with a DMA stream filling the receive buffer and another sending from the transmit
// ring. `dma` is a UART paired with both streams (uart_dma_init) and has to outlive `serial`.
// `rx_storage` is the circular buffer the stream writes into, so it is the receive ring: its
// size has to be a power of two from 2 to 32768 (the stream's count register is 16 bits, and
// the two halves have to be equal). `tx_size` the same. SERIAL_ERR_DMA when `dma` lacks one of
// the streams or the receive stream would not start, with the UART_DMA_STATUS as the code.
//
// Starts receiving at once. The stream interrupts are the binary's: call serial_dma_rx_irq and
// serial_dma_tx_irq from them, and serial_irq from the USART's, which in this mode only counts
// errors. What is different from interrupt mode: a byte with a framing or noise error is not
// thrown away (the stream moves it anyway), it is only counted; and the receive ring is
// overwritten from its oldest end when nobody reads fast enough, which `dropped` counts.
[[nodiscard]]
Serial_Result_t serial_init_dma(
    Serial_t *serial,
    Uart_Dma_t *dma,
    uint8_t *rx_storage,
    uint32_t rx_size,
    uint8_t *tx_storage,
    uint32_t tx_size
);

// Call from the USART interrupt handler.
void serial_irq(Serial_t *serial);

// DMA mode: call from the interrupt handler of the receive stream (it counts the laps of the
// buffer, so it has to run at least once per half buffer) and of the transmit stream (it ends
// a transfer and starts the next piece). Both ignore a serial that is not in DMA mode.
void serial_dma_rx_irq(Serial_t *serial);
void serial_dma_tx_irq(Serial_t *serial);

// Takes what is there, up to `len`. Returns the number of bytes, 0 when there is nothing.
[[nodiscard]]
size_t serial_read(Serial_t *serial, uint8_t *buf, size_t len);

// Queues what fits, up to `len`, and starts sending. Returns the number of bytes queued;
// less than `len` means the transmit ring is full, and the rest was not queued.
[[nodiscard]]
size_t serial_write(Serial_t *serial, const uint8_t *data, size_t len);

// A snapshot of the counters.
[[nodiscard]]
Serial_Stats_t serial_stats(const Serial_t *serial);

// Waits until everything queued has left the wire. Each of the two waits (transmit ring
// empty, shift register empty) polls up to `countdown` times.
[[nodiscard]]
Serial_Result_t serial_flush(Serial_t *serial, uint32_t countdown);

#endif //BLINK_SERIAL_H
