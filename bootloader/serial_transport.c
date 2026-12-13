//
// Created by ateco on 08/12/2026.
//


#include "serial_transport.h"


static Transport_Result_t make_transport(size_t byte_count, TRANSPORT_STATUS status) {

    return (Transport_Result_t){
        .bytes_count = byte_count,
        .status = status,
    };
}

[[nodiscard]]
static Transport_Result_t serial_transport_read(void *ctx, uint8_t *buf, const size_t len) {

    if (ctx == nullptr || buf == nullptr) {
        return make_transport(0, TRANSPORT_ERR_NULL);
    }

    return make_transport(serial_read(ctx, buf, len), TRANSPORT_OK);
}

[[nodiscard]]
static Transport_Result_t serial_transport_write(void *ctx, const uint8_t *data, const size_t len) {

    if (ctx == nullptr || data == nullptr) {
        return make_transport(0u, TRANSPORT_ERR_NULL);
    }

    return make_transport(serial_write(ctx, data, len), TRANSPORT_OK);
}

static Transport_Result_t serial_transport_reset(void *ctx) {

    if (ctx == nullptr) {
        return make_transport(0, TRANSPORT_ERR_NULL);
    }

    // drop whatever has been received and not read yet
    uint8_t discard[16];
    while (serial_read(ctx, discard, sizeof discard) != 0u) {}

    return make_transport(0, TRANSPORT_OK);
}

SERIAL_TRANSPORT_STATUS serial_transport_init(Serial_t *serial, Transport_t *out) {
    if (serial == nullptr || out == nullptr) {
        return SERIAL_TRANSPORT_ERR_NULL;
    }

    out->ctx = serial;
    out->read = serial_transport_read;
    out->write = serial_transport_write;
    out->reset = serial_transport_reset;

    return SERIAL_TRANSPORT_OK;
}
