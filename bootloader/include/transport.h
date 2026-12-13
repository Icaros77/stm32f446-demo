//
// Created by ateco on 08/12/2026.
//

#ifndef BLINK_TRANSPORT_H
#define BLINK_TRANSPORT_H

#include <stddef.h>
#include <stdint.h>

typedef enum : uint8_t {
    TRANSPORT_OK = 0u,
    TRANSPORT_ERR_NULL,
    TRANSPORT_ERR_BAD_LENGTH,
    TRANSPORT_ERR_TIMEOUT,
    TRANSPORT_ERR_IO,
} TRANSPORT_STATUS;

// TODO Rework the Transport_Result
typedef struct {
    size_t bytes_count;
    TRANSPORT_STATUS status;
} Transport_Result_t;

typedef struct {
    void *ctx;
    Transport_Result_t (*read) (void *ctx, uint8_t *buf, size_t len);
    Transport_Result_t (*write)(void *ctx, const uint8_t *data, size_t len);
    Transport_Result_t (*reset)(void *ctx);
} Transport_t;

#endif //BLINK_TRANSPORT_H
