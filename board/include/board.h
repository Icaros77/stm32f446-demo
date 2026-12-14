//
// Created by ateco on 12/12/2026.
//

#ifndef BLINK_BOARD_H
#define BLINK_BOARD_H

#include <stdint.h>

// NUCLEO-F446RE wiring. The only module that knows which pin is which and which peripheral
// sits behind it. Drivers know the chip, devices (mpu6050, servo) get their handles passed in.
//
// One header per feature (board_usart2.h, board_i2c1.h, ...) so a binary only sees, and only
// links, what it uses. This header holds what they all share: the result type.

typedef enum : uint8_t {
    BOARD_OK = 0u,
    BOARD_ERR_CLOCK,
    BOARD_ERR_SYSTICK,
    BOARD_ERR_USART2,
    BOARD_ERR_I2C1,
    BOARD_ERR_PWM,
    BOARD_ERR_TAKEN,        // the peripheral was already given away; `code` says which
    BOARD_ERR_DMA,
    BOARD_ERR_USART2_DMA,   // pairing USART2 with its streams failed; `code` is the UART_DMA_STATUS
    BOARD_ERR_ADC1,         // bringing up ADC1 failed; `code` is the ADC_STATUS (0 for bad arguments)
    BOARD_ERR_ADC2,         // bringing up the ADC2 scan failed in the ADC; `code` is the ADC_STATUS (0 for bad arguments)
    BOARD_ERR_ADC_DMA,      // pairing the ADC with its stream failed; `code` is the ADC_DMA_STATUS
    BOARD_ERR_TIMER,        // the trigger timer refused its rate; `code` is the TIMER_TRIGGER_STATUS
} BOARD_STATUS;

// Which peripheral a result is about: the `code` of a BOARD_ERR_TAKEN.
typedef enum : uint8_t {
    BOARD_USART2 = 1u,
    BOARD_I2C1,
    BOARD_TIM2,
    BOARD_ADC1,
    BOARD_ADC2,
    BOARD_DMA1_STREAM0 = 0x10u,         // the eight streams of DMA1, in order
    BOARD_DMA1_STREAM1,
    BOARD_DMA1_STREAM2,
    BOARD_DMA1_STREAM3,
    BOARD_DMA1_STREAM4,
    BOARD_DMA1_STREAM5,
    BOARD_DMA1_STREAM6,
    BOARD_DMA1_STREAM7,
    BOARD_DMA2_STREAM0 = 0x20u,         // the eight streams of DMA2, in order
    BOARD_DMA2_STREAM1,
    BOARD_DMA2_STREAM2,
    BOARD_DMA2_STREAM3,
    BOARD_DMA2_STREAM4,
    BOARD_DMA2_STREAM5,
    BOARD_DMA2_STREAM6,
    BOARD_DMA2_STREAM7,
} BOARD_PERIPHERAL;

// A peripheral that has a hard-wired role here (USART2, I2C1, TIM2) is given away once: its
// init fills a handle and keeps a claim flag, and a second init answers BOARD_ERR_TAKEN without
// touching anything. The matching `_release` hands it back. Two handles on the same registers
// would be a bug the compiler cannot see.
//
// status: which step failed. code: the driver's own status (0 when board itself refused the
// arguments, the BOARD_PERIPHERAL for BOARD_ERR_TAKEN). line: where in board it was decided. source is left 0, like in Flash_Result_t.
typedef struct {
    BOARD_STATUS status;
    uint32_t source;
    uint32_t code;
    uint32_t line;
} Board_Result_t;

#endif //BLINK_BOARD_H
