//
// A byte stream on top of a UART: two rings, the error counters and the interrupt service
// routine. It knows nothing about registers (that is uart), pins (that is board) or what the
// bytes mean (that is the protocol).
//

#ifndef BLINK_SERIAL_H
#define BLINK_SERIAL_H

#include <stddef.h>
#include <stdint.h>

#include "ring_buffer.h"
#include "uart.h"

typedef enum : uint8_t {
    SERIAL_OK = 0u,
    SERIAL_ERR_NULL,
    SERIAL_ERR_STORAGE,     // a ring size that is not a power of two, or zero
    SERIAL_ERR_TIMEOUT,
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
    uint32_t dropped;       // a byte arrived while the receive ring was full
    uint32_t overruns;
    uint32_t framing;
    uint32_t noise;
    uint32_t parity;
} Serial_Stats_t;

typedef struct {
    Uart_t *uart;
    Ring_Buffer rx;
    Ring_Buffer tx;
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

// Call from the USART interrupt handler.
void serial_irq(Serial_t *serial);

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
