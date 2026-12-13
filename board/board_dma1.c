//
// Created by ateco on 13/12/2026.
//

#include "board_dma1.h"
#include "board_internal.h"
#include "rcc.h"

#include <stdatomic.h>

constexpr uint8_t STREAM_COUNT = 8u;

// Bit n is set while stream n is given away. Static storage starts as 0: nothing is taken.
static atomic_uchar taken;

static DMA_Stream_TypeDef *const stream_registers[STREAM_COUNT] = {
    DMA1_Stream0, DMA1_Stream1, DMA1_Stream2, DMA1_Stream3,
    DMA1_Stream4, DMA1_Stream5, DMA1_Stream6, DMA1_Stream7,
};

// Streams 0..6 have lines 11..17 in a row, stream 7 is further out (47).
static const IRQn_Type stream_irqs[STREAM_COUNT] = {
    DMA1_Stream0_IRQn, DMA1_Stream1_IRQn, DMA1_Stream2_IRQn, DMA1_Stream3_IRQn,
    DMA1_Stream4_IRQn, DMA1_Stream5_IRQn, DMA1_Stream6_IRQn, DMA1_Stream7_IRQn,
};

Board_Result_t board_dma1_stream_init(Dma_t *out, const uint8_t stream, const Dma_Config *config) {

    if (out == nullptr || config == nullptr || stream >= STREAM_COUNT) {
        return RESULT_FAILED(BOARD_ERR_DMA, 0u);
    }

    const uint8_t bit = (uint8_t)(1u << stream);

    if ((atomic_fetch_or(&taken, bit) & bit) != 0u) {
        return RESULT_FAILED(BOARD_ERR_TAKEN, BOARD_DMA1_STREAM0 + stream);
    }

    rcc_enable_dma1(RCC);

    auto const dma_result = dma_init(out, DMA1, stream_registers[stream], stream, config);

    if (dma_result.status != DMA_OK) {
        atomic_fetch_and(&taken, (uint8_t)~bit);
        return RESULT_FAILED(BOARD_ERR_DMA, dma_result.status);
    }

    if (config->irq != 0u) {
        NVIC_EnableIRQ(stream_irqs[stream]);
    }

    return RESULT_OK();
}

void board_dma1_stream_release(const uint8_t stream) {

    if (stream >= STREAM_COUNT) {
        return;
    }

    atomic_fetch_and(&taken, (uint8_t)~(1u << stream));
}
