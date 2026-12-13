//
// Created by ateco on 08/12/2026.
//

#ifndef BLINK_SERIAL_TRANSPORT_H
#define BLINK_SERIAL_TRANSPORT_H


#include "transport.h"
#include "serial.h"

// here then we include the transport header

typedef enum: uint8_t {
    SERIAL_TRANSPORT_OK = 0u,
    SERIAL_TRANSPORT_ERR_NULL,
} SERIAL_TRANSPORT_STATUS;


[[nodiscard]]
SERIAL_TRANSPORT_STATUS serial_transport_init(Serial_t *serial, Transport_t *out);

#endif //BLINK_SERIAL_TRANSPORT_H
