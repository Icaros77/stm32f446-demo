//
// Shared by board_dma.c, board_dma1.c and board_dma2.c only, never included from outside the module.
//

#ifndef BLINK_BOARD_DMA_INTERNAL_H
#define BLINK_BOARD_DMA_INTERNAL_H

#include <stdatomic.h>
#include <stdint.h>

#include "board.h"
#include "dma.h"
#include "rcc.h"

constexpr uint8_t BOARD_DMA_STREAM_COUNT = 8u;

// What tells one DMA controller from the other: where it is, where its eight streams and their
// NVIC lines are, its clock, and the claim bits. Everything else (what a claim means, the order
// of the steps) is the same for both and lives once, in board_dma.c.
typedef struct {
    DMA_TypeDef *controller;
    DMA_Stream_TypeDef *const *streams;     // BOARD_DMA_STREAM_COUNT of them
    const IRQn_Type *irqs;                  // the same
    void (*enable_clock)(RCC_TypeDef *rcc);
    uint8_t first_id;                       // the BOARD_PERIPHERAL of stream 0: the code of a BOARD_ERR_TAKEN
    atomic_uchar *taken;                    // bit n is set while stream n is given away
} Board_Dma_Controller;

[[nodiscard]]
Board_Result_t board_dma_stream_init(
    const Board_Dma_Controller *controller, Dma_t *out, uint8_t stream, const Dma_Config *config
);

void board_dma_stream_release(const Board_Dma_Controller *controller, uint8_t stream);

#endif //BLINK_BOARD_DMA_INTERNAL_H
