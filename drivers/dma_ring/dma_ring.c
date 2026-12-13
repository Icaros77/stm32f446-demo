//
// Created by ateco on 14/12/2026.
//

#include "dma_ring.h"

#define RESULT_OK() ((Dma_Ring_Result_t){.status = DMA_RING_OK})
#define RESULT_FAILED(failed_status, detail) ((Dma_Ring_Result_t){ \
    .status = (failed_status), .code = (uint32_t)(detail), .line = __LINE__ \
})

constexpr uint32_t MAX_SIZE = 32768u;       // the stream's count register is 16 bits

[[nodiscard]]
static bool size_is_valid(const uint32_t size) {
    return size >= 2u && size <= MAX_SIZE && (size & (size - 1u)) == 0u;
}

// What the stream's config lacks to be watched by a ring
[[nodiscard]]
static uint32_t config_problems(const Dma_Config *config) {
    uint32_t bad = 0u;

    bad |= config->circular ? 0u : DMA_RING_BAD_NOT_CIRCULAR;
    bad |= config->direction == DMA_DIR_PERIPHERAL_TO_MEMORY ? 0u : DMA_RING_BAD_DIRECTION;
    bad |= (config->irq & DMA_IRQ_HALF_TRANSFER) != 0u ? 0u : DMA_RING_BAD_NO_HALF_IRQ;
    bad |= (config->irq & DMA_IRQ_TRANSFER_COMPLETE) != 0u ? 0u : DMA_RING_BAD_NO_FULL_IRQ;

    return bad;
}

Dma_Ring_Result_t dma_ring_init(Dma_Ring *out, Dma_t *stream, const uint32_t size) {

    if (out == nullptr || stream == nullptr || stream->stream == nullptr) {
        return RESULT_FAILED(DMA_RING_ERR_NULL, 0u);
    }

    if (!size_is_valid(size)) {
        return RESULT_FAILED(DMA_RING_ERR_SIZE, size);
    }

    const uint32_t bad = config_problems(&stream->config);

    if (bad != 0u) {
        return RESULT_FAILED(DMA_RING_ERR_CONFIG, bad);
    }

    out->stream = stream;
    out->size = size;
    out->consumed = 0u;
    atomic_init(&out->floor, 0u);
    out->dropped = 0u;

    return RESULT_OK();
}

uint32_t dma_ring_irq(Dma_Ring *ring) {

    if (ring == nullptr) {
        return 0u;
    }

    const uint32_t flags = dma_flags(ring->stream);
    const uint32_t half = ring->size / 2u;

    // one flag is one half of the buffer written; both set means the interrupt was late by one
    if ((flags & DMA_FLAG_HALF_TRANSFER) != 0u) {
        atomic_fetch_add_explicit(&ring->floor, half, memory_order_release);
    }

    if ((flags & DMA_FLAG_TRANSFER_COMPLETE) != 0u) {
        atomic_fetch_add_explicit(&ring->floor, half, memory_order_release);
    }

    dma_flags_clear(ring->stream, flags);

    return flags;
}

// How many items the stream has written in all (free-running, like `consumed`).
//
// The position says where the stream is inside the buffer, the floor which lap and half. The
// floor is read first: it is never ahead of the position, and it is behind by less than half a
// buffer when the interrupt is late, so the true count is in [floor, floor + size) and the
// position pins it down. A floor that moves on between the two reads only makes it staler, and
// stays inside that range.
[[nodiscard]]
static uint32_t produced(const Dma_Ring *ring) {

    const uint32_t floor = atomic_load_explicit(&ring->floor, memory_order_acquire);
    const uint32_t remaining = dma_remaining(ring->stream);
    const uint32_t mask = ring->size - 1u;
    const uint32_t position = ring->size - remaining;       // the size itself, at the end of a lap, is 0 under the mask

    return floor + ((position - floor) & mask);
}

uint32_t dma_ring_available(Dma_Ring *ring) {

    if (ring == nullptr) {
        return 0u;
    }

    const uint32_t written = produced(ring);
    uint32_t unread = written - ring->consumed;

    // more than a whole buffer unread: the stream has written over the oldest items
    if (unread > ring->size) {
        ring->dropped += unread - ring->size;
        ring->consumed = written - ring->size;
        unread = ring->size;
    }

    return unread;
}

uint32_t dma_ring_peek(Dma_Ring *ring, uint32_t *start) {

    if (ring == nullptr || start == nullptr) {
        return 0u;
    }

    const uint32_t unread = dma_ring_available(ring);

    if (unread == 0u) {
        return 0u;
    }

    const uint32_t index = ring->consumed & (ring->size - 1u);
    const uint32_t to_the_end = ring->size - index;

    *start = index;

    return unread < to_the_end ? unread : to_the_end;
}

bool dma_ring_consume(Dma_Ring *ring, const uint32_t n) {

    if (ring == nullptr || n > dma_ring_available(ring)) {
        return false;
    }

    ring->consumed += n;

    return true;
}

uint32_t dma_ring_dropped(const Dma_Ring *ring) {
    return ring == nullptr ? 0u : ring->dropped;
}
