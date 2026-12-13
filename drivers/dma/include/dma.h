//
// Created by ateco on 13/12/2026.
//

#ifndef BLINK_DMA_H
#define BLINK_DMA_H

#include <stdbool.h>
#include <stdint.h>

#include "stm32f4xx.h"

// One DMA stream: copies bytes between memory and a peripheral register without the CPU.
// It knows nothing about what the bytes mean (that is for the module that uses it, for
// example serial), and nothing about which stream serves which peripheral (that is board).
//
// The memory address counts up and the peripheral address stays. An item is 8, 16 or 32 bits wide
// (Dma_Config.data_size), the same in memory and in the peripheral register: a byte of a UART, a
// half-word of an ADC result. Counts are in items and not in bytes.

typedef enum : uint8_t {
    DMA_OK = 0u,
    DMA_ERR_NULL,
    DMA_ERR_CONFIG,         // a stream, a channel, a direction, a priority or an irq out of range
    DMA_ERR_BUSY,           // the stream is running, and what was asked needs it stopped
    DMA_ERR_COUNT,          // a transfer of zero items
    DMA_ERR_ALIGN,          // an address that is not a multiple of the item size
    DMA_ERR_TIMEOUT,        // the stream did not report itself stopped
} DMA_STATUS;

typedef enum : uint8_t {
    DMA_OP_INIT = 0u,
    DMA_OP_START,
    DMA_OP_STOP,
} DMA_OP;

// status: the outcome. When it is not DMA_OK:
//   operation  which operation failed
//   code       the stream's CR at the time for a busy or timed out stream, 0 otherwise
//   line       where in dma.c it was decided
// `source` is left to the layer above, which knows what to call this driver in a log.
typedef struct {
    DMA_STATUS status;
    DMA_OP operation;
    uint32_t source;
    uint32_t code;
    uint32_t line;
} Dma_Result_t;

typedef enum : uint8_t {
    DMA_DIR_PERIPHERAL_TO_MEMORY = 0u,
    DMA_DIR_MEMORY_TO_PERIPHERAL,
} DMA_DIR;

typedef enum : uint8_t {
    DMA_PRIORITY_LOW = 0u,
    DMA_PRIORITY_MEDIUM,
    DMA_PRIORITY_HIGH,
    DMA_PRIORITY_VERY_HIGH,
} DMA_PRIORITY;

// Which events raise the stream's interrupt. Same bits as the interrupt enables of CR, so a
// set of them is simply or-ed together in Dma_Config.irq.
typedef enum : uint32_t {
    DMA_IRQ_DIRECT_MODE_ERROR = 1u << 1,
    DMA_IRQ_TRANSFER_ERROR    = 1u << 2,
    DMA_IRQ_HALF_TRANSFER     = 1u << 3,
    DMA_IRQ_TRANSFER_COMPLETE = 1u << 4,
} DMA_IRQ;

// The five status flags of one stream, as dma_flags() returns them and dma_flags_clear() takes
// them. The same bits for every stream: where they sit in the controller's registers is the
// driver's business.
typedef enum : uint32_t {
    DMA_FLAG_FIFO_ERROR        = 1u << 0,
    DMA_FLAG_DIRECT_MODE_ERROR = 1u << 2,
    DMA_FLAG_TRANSFER_ERROR    = 1u << 3,
    DMA_FLAG_HALF_TRANSFER     = 1u << 4,
    DMA_FLAG_TRANSFER_COMPLETE = 1u << 5,
} DMA_FLAG;

// The width of one item, as the PSIZE and MSIZE fields of CR encode it
typedef enum : uint8_t {
    DMA_SIZE_8BIT = 0u,
    DMA_SIZE_16BIT,
    DMA_SIZE_32BIT,
} DMA_SIZE;

typedef struct {
    uint8_t channel;            // 0..7: which peripheral request the stream serves
    DMA_DIR direction;
    bool circular;              // restart by itself at the end: the count reloads
    DMA_PRIORITY priority;
    uint32_t irq;               // a set of DMA_IRQ
    DMA_SIZE data_size;         // one item in memory and in the peripheral; the zero value is 8 bit
} Dma_Config;

typedef struct {
    DMA_TypeDef *controller;
    DMA_Stream_TypeDef *stream;
    uint8_t index;              // 0..7: the stream's number on its controller
    Dma_Config config;          // what dma_init was given, so a user can check the stream suits it
} Dma_t;

// Writes the stream's control register from `config`: channel, direction, priority, circular
// mode, item size and interrupts. Does not start it. The stream has to be stopped (DMA_ERR_BUSY if not).
// `out` is only written on DMA_OK. `index` is needed because the flags of stream 0..3 and of
// stream 4..7 sit in different registers.
[[nodiscard]]
Dma_Result_t dma_init(
    Dma_t *out,
    DMA_TypeDef *controller,
    DMA_Stream_TypeDef *stream,
    uint8_t index,
    const Dma_Config *config
);

// Clears the stream's flags, loads the addresses and the count, and starts it. `peripheral` is
// the address of the peripheral's data register, `count` the number of items, not bytes (the
// size of the buffer in items, in circular mode). Both addresses have to be multiples of the item
// size, or the controller misbehaves: DMA_ERR_ALIGN, with the address as code, and nothing is
// written. The stream has to be stopped (DMA_ERR_BUSY if not).
[[nodiscard]]
Dma_Result_t dma_start(Dma_t *dma, uintptr_t peripheral, void *memory, uint16_t count);

// Asks the stream to stop and waits, bounded, until it says it has (it finishes the transfer
// it is in the middle of). A stream that is already stopped answers DMA_OK at once.
[[nodiscard]]
Dma_Result_t dma_stop(Dma_t *dma);

// Is the stream enabled? In normal mode the chip clears EN by itself when the count reaches 0, so
// this is how to tell a transfer is still going. A null handle is not running.
[[nodiscard]]
bool dma_is_running(const Dma_t *dma);

// How many items are still to go. In circular mode the write position in the buffer, in items, is
// the buffer size minus this.
[[nodiscard]]
uint16_t dma_remaining(const Dma_t *dma);

// The stream's flags, a set of DMA_FLAG.
[[nodiscard]]
uint32_t dma_flags(const Dma_t *dma);

// Clears the given flags (a set of DMA_FLAG) and leaves the others, also those of the
// neighbouring streams.
void dma_flags_clear(Dma_t *dma, uint32_t flags);

#endif //BLINK_DMA_H
