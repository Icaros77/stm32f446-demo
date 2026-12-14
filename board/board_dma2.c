//
// Created by ateco on 14/12/2026.
//

#include "board_dma2.h"
#include "board_dma_internal.h"

// Bit n is set while stream n is given away. Static storage starts as 0: nothing is taken.
static atomic_uchar taken;

static DMA_Stream_TypeDef *const stream_registers[BOARD_DMA_STREAM_COUNT] = {
    DMA2_Stream0, DMA2_Stream1, DMA2_Stream2, DMA2_Stream3,
    DMA2_Stream4, DMA2_Stream5, DMA2_Stream6, DMA2_Stream7,
};

// Streams 0..4 have lines 56..60 in a row, streams 5..7 are further out (68..70).
static const IRQn_Type stream_irqs[BOARD_DMA_STREAM_COUNT] = {
    DMA2_Stream0_IRQn, DMA2_Stream1_IRQn, DMA2_Stream2_IRQn, DMA2_Stream3_IRQn,
    DMA2_Stream4_IRQn, DMA2_Stream5_IRQn, DMA2_Stream6_IRQn, DMA2_Stream7_IRQn,
};

static const Board_Dma_Controller dma2 = {
    .controller = DMA2,
    .streams = stream_registers,
    .irqs = stream_irqs,
    .enable_clock = rcc_enable_dma2,
    .first_id = BOARD_DMA2_STREAM0,
    .taken = &taken,
};

Board_Result_t board_dma2_stream_init(Dma_t *out, const uint8_t stream, const Dma_Config *config) {
    return board_dma_stream_init(&dma2, out, stream, config);
}

void board_dma2_stream_release(const uint8_t stream) {
    board_dma_stream_release(&dma2, stream);
}
