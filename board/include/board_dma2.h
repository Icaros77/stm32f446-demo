//
// Created by ateco on 14/12/2026.
//

#ifndef BLINK_BOARD_DMA2_H
#define BLINK_BOARD_DMA2_H

#include <stdint.h>

#include "board.h"
#include "dma.h"

// The eight streams of DMA2: the same as board_dma1.h for the other controller, which is the one
// ADC1 is served by (stream 0 or 4, channel 0). Its clock is its own (AHB1), its registers and NVIC
// lines are its own (56..60, then 68..70), and the claim of a stream is separate from the same
// stream number on DMA1: taking DMA1 stream 5 leaves DMA2 stream 5 free.

// Takes DMA2 stream `stream` (0..7): enables the DMA2 clock, configures the stream from `config`
// (it does not start it) and, when `config->irq` asks for interrupts, enables the stream's line
// in the NVIC. The stream's interrupt handler is the binary's own. `out` is only written on
// BOARD_OK.
//
// A stream is given away once: a second call for the same stream answers BOARD_ERR_TAKEN (code
// BOARD_DMA2_STREAM0 + stream) and touches nothing; a failed init gives it back. A stream out of
// range, or a null argument, is a BOARD_ERR_DMA with code 0 and takes nothing.
[[nodiscard]]
Board_Result_t board_dma2_stream_init(Dma_t *out, uint8_t stream, const Dma_Config *config);

// Hands the stream back, so it can be taken again. Only the claim, not the hardware: the caller
// stops the stream (dma_stop) first. A stream out of range is ignored.
void board_dma2_stream_release(uint8_t stream);

#endif //BLINK_BOARD_DMA2_H
