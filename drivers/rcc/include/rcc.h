//
// Created by ateco on 23/11/2026.
//

#ifndef BLINK_RCC_H
#define BLINK_RCC_H

#include <stdint.h>
#include <stdbool.h>

#include "stm32f4xx.h"

typedef enum {
    RCC_OK = 0,
    RCC_PWR_CSR_ODRDY_NOT_READY,
    RCC_PWR_CSR_ODSWRDY_NOT_READY,
    RCC_CR_HSERDY_NOT_READY,
    RCC_FLASH_ACR_LATENCY_NOT_SET,
    RCC_CR_PLLRDY_NOT_READY,
    RCC_CFGR_SW_NOT_READY,
    RCC_CONFIG_INVALID,
} RCC_INIT_STATUS_CODE;

typedef enum {
    RCC_MCO1_SRC_HSI = 0b00,
    RCC_MCO1_SRC_LSE = 0b01,
    RCC_MCO1_SRC_HSE = 0b10,
    RCC_MCO1_SRC_PLL = 0b11,
} RCC_MCO1_SOURCE;

typedef enum {
    RCC_MCO1_DIV_NONE = 0b000,
    RCC_MCO1_DIV_2 = 0b100,
    RCC_MCO1_DIV_3 = 0b101,
    RCC_MCO1_DIV_4 = 0b110,
    RCC_MCO1_DIV_5 = 0b111,
} RCC_MCO1_PRESCALER;

typedef struct {
    uint32_t hse_hz;
    uint32_t pllm;
    uint32_t plln;
    uint32_t pllp;
    uint32_t ahb_div;
    uint32_t apb1_div;
    uint32_t apb2_div;
} RCC_Config;

typedef enum {
    RCC_CONFIG_OK = 0,
    RCC_CONFIG_NULL, // NULL config or output
    RCC_CONFIG_HSE_ZERO,
    RCC_CONFIG_PLLM_RANGE, // M not in 2..63
    RCC_CONFIG_PLLN_RANGE, // N not in 50..432
    RCC_CONFIG_PLLP_INVALID, // not 2, 4, 6 or 8
    RCC_CONFIG_VCO_IN_RANGE, // hse/M not in 1..2 MHz
    RCC_CONFIG_VCO_OUT_RANGE, // VCO not in 100..432 MHz
    RCC_CONFIG_SYSCLK_TOO_HIGH, // > 180 MHz
    RCC_CONFIG_AHB_DIV_INVALID, // not 1,2,4,8,16,64,128,256,512
    RCC_CONFIG_APB1_DIV_INVALID, // not 1,2,4,8,16
    RCC_CONFIG_APB2_DIV_INVALID,
    RCC_CONFIG_APB1_TOO_HIGH, // > 45 MHz
    RCC_CONFIG_APB2_TOO_HIGH, // > 90 MHz
} RCC_CONFIG_STATUS;


typedef struct {
    uint32_t sysclk_hz;
    uint32_t hclk_hz;
    uint32_t apb1_hz;
    uint32_t apb2_hz;
} RCC_Clocks;


// TODO Need to add a proper Rcc_t wrapper that contains various information

[[nodiscard]]
bool rcc_clocks_read(const RCC_TypeDef *rcc, uint32_t hse_hz, RCC_Clocks *clocks);

[[nodiscard]]
RCC_INIT_STATUS_CODE rcc_clock_init(
    RCC_TypeDef *rcc,
    FLASH_TypeDef *flash,
    PWR_TypeDef *pwr,
    const RCC_Config *config,
    RCC_Clocks *out
);

[[nodiscard]]
RCC_CONFIG_STATUS rcc_config_verify(const RCC_Config *config, RCC_Clocks *out);

void rcc_enable_usart2(RCC_TypeDef *rcc);
void rcc_enable_i2c1(RCC_TypeDef *rcc);
void rcc_mco1_enable(RCC_TypeDef *rcc, RCC_MCO1_SOURCE source, RCC_MCO1_PRESCALER psc);

void rcc_enable_tim2(RCC_TypeDef *rcc);

void rcc_enable_gpioa(RCC_TypeDef *rcc);
void rcc_enable_gpiob(RCC_TypeDef *rcc);
void rcc_enable_gpioc(RCC_TypeDef *rcc);

void rcc_enable_dma1(RCC_TypeDef *rcc);
void rcc_enable_dma2(RCC_TypeDef *rcc);

void rcc_enable_adc1(RCC_TypeDef *rcc);
void rcc_enable_adc2(RCC_TypeDef *rcc);

void rcc_enable_tim8(RCC_TypeDef *rcc);

#define RCC_CONFIG_180MHZ ((RCC_Config){ \
    .hse_hz = 8000000u, \
    .pllm = 4u, \
    .plln = 180u, \
    .pllp = 2u, \
    .ahb_div = 1u, \
    .apb1_div = 4u, \
    .apb2_div = 2u \
})

#endif //BLINK_RCC_H
