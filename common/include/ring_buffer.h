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

#endif //BLINK_RING_BUFFER_H