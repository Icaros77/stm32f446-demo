//
// Shared by serial.c and serial_dma.c only, never included from outside the module.
//

#ifndef BLINK_SERIAL_INTERNAL_H
#define BLINK_SERIAL_INTERNAL_H

#include "serial.h"

#define RESULT_OK(op) ((Serial_Result_t){ .operation = (op) })
#define RESULT_FAILED(op, failed_status, detail) ((Serial_Result_t){ \
    .status = (failed_status), .operation = (op), .code = (uint32_t)(detail), .line = __LINE__ \
})

// The DMA mode's side of the public functions: serial.c calls these when serial->mode says so.
void serial_dma_uart_irq(Serial_t *serial);
size_t serial_dma_read(Serial_t *serial, uint8_t *buf, size_t len);
size_t serial_dma_write(Serial_t *serial, const uint8_t *data, size_t len);

#endif //BLINK_SERIAL_INTERNAL_H
