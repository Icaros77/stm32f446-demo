//
// Created by ateco on 14/12/2026.
//

#ifndef BLINK_DMA_RING_H
#define BLINK_DMA_RING_H

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

#include "dma.h"

// The CPU's side of a circular buffer that a DMA stream fills: how much the stream has written
// in all, what the reader has taken, and when the stream has lapped the reader. It counts in
// items, whatever their width: bytes of a UART, 16-bit samples of an ADC. The buffer itself
// belongs to whoever started the stream; the ring only gives indices into it.
//
// This struct is made for one stream: it holds a pointer to it, because the count is worked out
// from two reads that have to happen in a fixed order (see dma_ring_available) and only the ring
// can make sure of that. It is not a general ring buffer: for bytes the CPU writes, there is
// `ring_buffer`.
//
// Who calls what: the stream's interrupt handler calls dma_ring_irq; the reader, in the main
// context, calls the rest. Nothing else is shared between the two.

typedef enum : uint8_t {
    DMA_RING_OK = 0u,
    DMA_RING_ERR_NULL,
    DMA_RING_ERR_SIZE,      // not a power of two from 2 to 32768; `code` is the size
    DMA_RING_ERR_CONFIG,    // the stream is not set up to be watched; `code` is a set of DMA_RING_BAD_*
} DMA_RING_STATUS;

// What is wrong with the stream's config, as a set in the `code` of DMA_RING_ERR_CONFIG
typedef enum : uint32_t {
    DMA_RING_BAD_NOT_CIRCULAR = 1u << 0,
    DMA_RING_BAD_DIRECTION    = 1u << 1,    // the ring follows a stream that writes memory
    DMA_RING_BAD_NO_HALF_IRQ  = 1u << 2,    // without the half-transfer interrupt the laps are not counted
    DMA_RING_BAD_NO_FULL_IRQ  = 1u << 3,    // and neither without the transfer-complete one
} DMA_RING_BAD;

// dma_ring_init is the only function that can fail, so this has no `operation`.
typedef struct {
    DMA_RING_STATUS status;
    uint32_t code;
    uint32_t line;          // where in dma_ring.c it was decided
} Dma_Ring_Result_t;

typedef struct {
    Dma_t *stream;
    uint32_t size;                  // items in the buffer
    uint32_t consumed;              // items read in all, free-running; the reader's
    _Atomic uint32_t floor;         // items the finished halves add up to; the interrupt's
    uint32_t dropped;               // items overwritten before they were read
} Dma_Ring;

// Binds the ring to `stream`, whose buffer has `size` items, and starts counting from 0. The
// stream has to be circular, peripheral to memory, with the half-transfer and the
// transfer-complete interrupts on (its config says, see Dma_t). Call it BEFORE the stream
// starts: the counts are right only if the stream starts at the first item of the buffer and
// the ring starts at 0. `out` is only written on DMA_RING_OK.
[[nodiscard]]
Dma_Ring_Result_t dma_ring_init(Dma_Ring *out, Dma_t *stream, uint32_t size);

// For the stream's interrupt handler: counts the halves of the buffer the stream has finished,
// clears the stream's flags and returns what they were (a set of DMA_FLAG), so the caller can
// count the errors. It has to run at least once per half buffer. Safe with a null ring.
uint32_t dma_ring_irq(Dma_Ring *ring);

// How many items are waiting to be read, at most `size`. Reads the interrupt's count first and
// the stream's position after: the first can only be behind the truth, by less than half a
// buffer, and the position then pins the truth down inside that window. Read the other way
// round, a half finished between the two reads would be counted twice.
//
// When more than a whole buffer is waiting, the stream has written over the oldest items: they
// are skipped, the newest `size` are kept, and the lost ones are added to `dropped`.
[[nodiscard]]
uint32_t dma_ring_available(Dma_Ring *ring);

// The longest run of waiting items that is contiguous in the buffer (up to the end of it), and
// its index in `*start`. 0 when nothing is waiting, and `*start` untouched. Item number `start`
// is where the caller reads, in whatever type the buffer is.
[[nodiscard]]
uint32_t dma_ring_peek(Dma_Ring *ring, uint32_t *start);

// Marks `n` items as read. false, and nothing marked, when fewer than `n` are waiting. If
// `dropped` is not the same as it was at the dma_ring_peek the items came from, the stream
// wrote over them while they were being read, and they are not to be trusted.
[[nodiscard]]
bool dma_ring_consume(Dma_Ring *ring, uint32_t n);

// Items lost to a lap, in all. Settled by dma_ring_available, dma_ring_peek and dma_ring_consume.
[[nodiscard]]
uint32_t dma_ring_dropped(const Dma_Ring *ring);

#endif //BLINK_DMA_RING_H
