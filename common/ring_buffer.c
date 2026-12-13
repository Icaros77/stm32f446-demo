//
// Created by ateco on 29/11/2026.
//

#include "ring_buffer.h"

bool ring_buffer_init(Ring_Buffer *rb, uint8_t *storage, uint32_t size) {

    if (size == 0u) {
        return false;
    }

    if ((size & (size - 1)) != 0) {
        return false;
    }

    rb->data = storage;
    rb->mask = size - 1;
    atomic_init(&rb->head, 0u);
    atomic_init(&rb->tail, 0u);

    return true;
}

bool ring_buffer_push(Ring_Buffer *rb, uint8_t byte) {

    uint32_t head = atomic_load_explicit(&rb->head, memory_order_relaxed);
    uint32_t tail = atomic_load_explicit(&rb->tail, memory_order_acquire);

    if (head - tail == rb->mask + 1) {
        return false;
    }

    rb->data[head & rb->mask] = byte;
    atomic_store_explicit(&rb->head, head + 1, memory_order_release);

    return true;
}

bool ring_buffer_pop(Ring_Buffer *rb, uint8_t *out) {

    uint32_t head = atomic_load_explicit(&rb->head, memory_order_acquire);
    uint32_t tail = atomic_load_explicit(&rb->tail, memory_order_relaxed);

    if (head == tail) {
        return false;
    }

    *out = rb->data[tail & rb->mask];
    atomic_store_explicit(&rb->tail, tail + 1, memory_order_release);

    return true;
}

uint32_t ring_buffer_count(const Ring_Buffer *rb) {

    uint32_t head = atomic_load_explicit(&rb->head, memory_order_relaxed);
    uint32_t tail = atomic_load_explicit(&rb->tail, memory_order_relaxed);

    return head - tail;
}

uint32_t ring_buffer_peek(const Ring_Buffer *rb, const uint8_t **out) {

    uint32_t head = atomic_load_explicit(&rb->head, memory_order_acquire);
    uint32_t tail = atomic_load_explicit(&rb->tail, memory_order_relaxed);

    uint32_t available = head - tail;

    if (available == 0u) {
        return 0u;
    }

    uint32_t start = tail & rb->mask;
    uint32_t to_the_end = rb->mask + 1u - start;

    *out = &rb->data[start];

    return available < to_the_end ? available : to_the_end;
}

bool ring_buffer_consume(Ring_Buffer *rb, uint32_t n) {

    uint32_t head = atomic_load_explicit(&rb->head, memory_order_acquire);
    uint32_t tail = atomic_load_explicit(&rb->tail, memory_order_relaxed);

    if (n > head - tail) {
        return false;
    }

    atomic_store_explicit(&rb->tail, tail + n, memory_order_release);

    return true;
}
