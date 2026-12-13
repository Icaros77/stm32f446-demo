//
// Created by ateco on 13/12/2026.
//

#include "board_dma1.h"
#include "board_dma_internal.h"

// Bit n is set while stream n is given away. Static storage starts as 0: nothing is taken.
static atomic_uchar taken;

static DMA_Stream_TypeDef *const stream_registers[BOARD_DMA_STREAM_COUNT] = {
    DMA1_Stream0, DMA1_Stream1, DMA1_Stream2, DMA1_Stream3,
    DMA1_Stream4, DMA1_Stream5, DMA1_Stream6, DMA1_Stream7,
};

// Streams 0..6 have lines 11..17 in a row, stream 7 is further out (47).
static const IRQn_Type stream_irqs[BOARD_DMA_STREAM_COUNT] = {
    DMA1_Stream0_IRQn, DMA1_Stream1_IRQn, DMA1_Stream2_IRQn, DMA1_Stream3_IRQn,
    DMA1_Stream4_IRQn, DMA1_Stream5_IRQn, DMA1_Stream6_IRQn, DMA1_Stream7_IRQn,
};

static const Board_Dma_Controller dma1 = {
    .controller = DMA1,
    .streams = stream_registers,
    .irqs = stream_irqs,
    .enable_clock = rcc_enable_dma1,
    .first_id = BOARD_DMA1_STREAM0,
    .taken = &taken,
};

Board_Result_t board_dma1_stream_init(Dma_t *out, const uint8_t stream, const Dma_Config *config) {
    return board_dma_stream_init(&dma1, out, stream, config);
}

void board_dma1_stream_release(const uint8_t stream) {
    board_dma_stream_release(&dma1, stream);
}
