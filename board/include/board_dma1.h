//
// Created by ateco on 13/12/2026.
//

#ifndef BLINK_BOARD_DMA1_H
#define BLINK_BOARD_DMA1_H

#include <stdint.h>

#include "board.h"
#include "dma.h"

// The eight streams of DMA1. Which stream serves which peripheral request is for the module
// that wires that peripheral (it knows its stream and channel); what this one knows is the
// controller itself: its clock, which register block each stream is, its NVIC line, and that a
// stream can only have one owner.

// Takes DMA1 stream `stream` (0..7): enables the DMA1 clock, configures the stream from `config`
// (it does not start it) and, when `config->irq` asks for interrupts, enables the stream's line
// in the NVIC. The stream's interrupt handler is the binary's own, as with USART2.
// `out` is only written on BOARD_OK.
//
// A stream is given away once: a second call for the same stream answers BOARD_ERR_TAKEN (code
// BOARD_DMA1_STREAM0 + stream) and touches nothing; a failed init gives it back. The other
// streams are not affected. A stream out of range, or a null argument, is a BOARD_ERR_DMA with
// code 0 and takes nothing.
[[nodiscard]]
Board_Result_t board_dma1_stream_init(Dma_t *out, uint8_t stream, const Dma_Config *config);

// Hands the stream back, so it can be taken again. Only the claim, not the hardware: the caller
// stops the stream (dma_stop) first. A stream out of range is ignored.
void board_dma1_stream_release(uint8_t stream);

#endif //BLINK_BOARD_DMA1_H
