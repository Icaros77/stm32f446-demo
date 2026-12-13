//
// Created by ateco on 12/12/2026.
//

#ifndef BLINK_BOARD_USART2_H
#define BLINK_BOARD_USART2_H

#include "board.h"
#include "rcc.h"
#include "uart.h"

// PA2 TX / PA3 RX, AF7: wired to the ST-Link virtual COM port. Fills the caller's `out`, board
// keeps no state. Also enables the USART2 line in the NVIC; the USART2_IRQHandler is the
// binary's own, since what an interrupt means (buffering, DMA, ...) is not a board fact.
// `out` is only written on BOARD_OK.
[[nodiscard]]
Board_Result_t board_usart2_init(Uart_t *out, const RCC_Clocks *clocks, uint32_t baud);

#endif //BLINK_BOARD_USART2_H
