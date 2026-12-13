//
// Created by ateco on 12/12/2026.
//

#include "board_usart2.h"
#include "board_internal.h"
#include "gpio.h"

#include <stdatomic.h>

// static storage is a clear flag: nobody has taken USART2 yet
static atomic_flag taken;

Board_Result_t board_usart2_init(Uart_t *out, const RCC_Clocks *clocks, const uint32_t baud) {

    if (out == nullptr || clocks == nullptr) {
        return RESULT_FAILED(BOARD_ERR_USART2, 0u);
    }

    if (atomic_flag_test_and_set(&taken)) {
        return RESULT_FAILED(BOARD_ERR_TAKEN, BOARD_USART2);
    }

    rcc_enable_usart2(RCC);
    rcc_enable_gpioa(RCC);

    gpio_set_alternate(GPIOA, 2u, 7u);
    gpio_set_alternate(GPIOA, 3u, 7u);

    gpio_set_speed(GPIOA, 2u, GPIO_SPEED_LOW);

    const UART_CONFIG config = {.baud_rate = baud};
    auto const uart_result = uart_init(out, USART2, &config, clocks->apb1_hz);

    if (uart_result.status != UART_OK) {
        atomic_flag_clear(&taken);
        return RESULT_FAILED(BOARD_ERR_USART2, uart_result.status);
    }

    NVIC_EnableIRQ(USART2_IRQn);

    return RESULT_OK();
}

void board_usart2_release(void) {
    atomic_flag_clear(&taken);
}
