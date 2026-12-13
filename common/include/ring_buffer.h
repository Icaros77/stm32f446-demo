//
// Created by ateco on 29/11/2026.
//

#ifndef BLINK_RING_BUFFER_H
#define BLINK_RING_BUFFER_H

#include <stdatomic.h>
#include <stdint.h>
#include <stdbool.h>

typedef struct {
    uint8_t *data;
    uint32_t mask;
    _Atomic uint32_t head;
    _Atomic uint32_t tail;
} Ring_Buffer;

[[nodiscard]]
bool ring_buffer_init(Ring_Buffer *rb, uint8_t *storage, uint32_t size);
[[nodiscard]]
bool ring_buffer_push(Ring_Buffer *rb, uint8_t byte);
[[nodiscard]]
bool ring_buffer_pop(Ring_Buffer *rb, uint8_t *out);
[[nodiscard]]
uint32_t ring_buffer_count(const Ring_Buffer *rb);

// For a reader that does not copy byte by byte (a DMA transfer reads the storage itself): the
// longest run of bytes that can be read in one piece. That stops at the end of the storage, so
// it can be less than ring_buffer_count (the rest is after the wrap: peek again after consuming
// this piece). `*out` points at the first byte, inside the ring's storage, and is only valid
// until the bytes are consumed. Returns the length, 0 when the ring is empty (`*out` is then
// left alone).
[[nodiscard]]
uint32_t ring_buffer_peek(const Ring_Buffer *rb, const uint8_t **out);

// Drops the `n` oldest bytes, as if they had been popped. Only for the one reader of the ring.
// `n` larger than the count is refused (false) and drops nothing.
[[nodiscard]]
bool ring_buffer_consume(Ring_Buffer *rb, uint32_t n);

#endif //BLINK_RING_BUFFER_H