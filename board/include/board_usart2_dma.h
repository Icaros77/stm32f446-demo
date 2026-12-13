//
// Created by ateco on 14/12/2026.
//

#ifndef BLINK_BOARD_USART2_DMA_H
#define BLINK_BOARD_USART2_DMA_H

#include "board.h"
#include "dma.h"
#include "uart.h"
#include "uart_dma.h"

// USART2 on DMA1. The wiring is a fact of the chip (RM0390, the DMA1 request table): USART2_RX is
// stream 5 and USART2_TX is stream 6, both on channel 4. This is the one place that knows it.
//
// Takes the stream of each direction asked for, configures them and pairs them with `uart` (the
// handle board_usart2_init filled; nothing is started):
//   rx  stream 5, channel 4, peripheral to memory, circular, high priority; interrupts on the
//       half and the full transfer (the reader counts the laps, to see an overrun) and on error
//   tx  stream 6, channel 4, memory to peripheral, normal, medium priority; interrupts on the
//       end of the transfer and on error
// `rx` and `tx` are the caller's storage; pass nullptr for a direction that stays on interrupts
// (not both). `out` is only written on BOARD_OK. The interrupt handlers of the two streams are
// the binary's own.
//
// A stream is given away once (see board_dma1.h): BOARD_ERR_TAKEN names the one that was not
// free, and then nothing stays taken. Bad arguments are BOARD_ERR_USART2_DMA with code 0, a stream
// the dma driver refused is BOARD_ERR_DMA, and a pairing that does not suit is
// BOARD_ERR_USART2_DMA with the UART_DMA_STATUS as code. Failures take nothing.
[[nodiscard]]
Board_Result_t board_usart2_dma_init(Uart_Dma_t *out, Uart_t *uart, Dma_t *rx, Dma_t *tx);

// Gives back the streams `pair` holds, so they can be taken again. Only the claims: the caller
// stops the transfers (uart_dma_stop) first. A null pair is ignored.
void board_usart2_dma_release(const Uart_Dma_t *pair);

#endif //BLINK_BOARD_USART2_DMA_H
