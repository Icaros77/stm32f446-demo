//
// Created by ateco on 23/11/2026.
//

#include "rcc.h"

#include "common.h"

void rcc_enable_gpioa(RCC_TypeDef *rcc) {
    rcc->AHB1ENR |= RCC_AHB1ENR_GPIOAEN;
}

void rcc_enable_gpiob(RCC_TypeDef *rcc) {
    rcc->AHB1ENR |= RCC_AHB1ENR_GPIOBEN;
}

void rcc_enable_gpioc(RCC_TypeDef *rcc) {
    rcc->AHB1ENR |= RCC_AHB1ENR_GPIOCEN;
}

void rcc_mco1_enable(RCC_TypeDef *rcc, RCC_MCO1_SOURCE src, RCC_MCO1_PRESCALER psc) {

    rcc->CFGR &= ~RCC_CFGR_MCO1_Msk;
    rcc->CFGR |= (uint32_t)src << RCC_CFGR_MCO1_Pos;
    rcc->CFGR &= ~RCC_CFGR_MCO1PRE_Msk;
    rcc->CFGR |= (uint32_t)psc << RCC_CFGR_MCO1PRE_Pos;
}

void rcc_enable_usart2(RCC_TypeDef *rcc) {
    rcc->APB1ENR |= RCC_APB1ENR_USART2EN;
}

void rcc_enable_i2c1(RCC_TypeDef *rcc) {
    rcc->APB1ENR |= RCC_APB1ENR_I2C1EN;
}

bool rcc_clocks_read(const RCC_TypeDef *rcc, const uint32_t hse_hz, RCC_Clocks *out) {
    // HPRE / PPRE field -> divider. Fields below the first "divide" code mean /1.
    static const uint16_t ahb_div[16] = {1, 1, 1, 1, 1, 1, 1, 1, 2, 4, 8, 16, 64, 128, 256, 512};
    static const uint8_t apb_div[8] = {1, 1, 1, 1, 2, 4, 8, 16};

    if (rcc == nullptr || out == nullptr) {
        return false;
    }

    uint32_t cfgr = rcc->CFGR;
    uint32_t sws = (cfgr & RCC_CFGR_SWS_Msk) >> RCC_CFGR_SWS_Pos;
    uint32_t sysclk;

    switch (sws) {
        case 0u:
            sysclk = 16000000u;
            break;
        case 1u:
            if (hse_hz == 0) {
                return false;
            }
            sysclk = hse_hz;
            break;
        case 2u: {
            uint32_t pllcfgr = rcc->PLLCFGR;
            uint32_t m = (pllcfgr & RCC_PLLCFGR_PLLM_Msk) >> RCC_PLLCFGR_PLLM_Pos;
            uint32_t n = (pllcfgr & RCC_PLLCFGR_PLLN_Msk) >> RCC_PLLCFGR_PLLN_Pos;
            uint32_t p = (((pllcfgr & RCC_PLLCFGR_PLLP_Msk) >> RCC_PLLCFGR_PLLP_Pos) + 1u) * 2u;
            bool from_hse = (pllcfgr & RCC_PLLCFGR_PLLSRC_Msk) != 0;

            if (m < 2u || (from_hse && hse_hz == 0)) {
                return false;
            }

            uint32_t input = from_hse ? hse_hz : 16000000u;
            // divide first: input / m * n stays inside 32 bits, input * n may not
            sysclk = (input / m) * n / p;
            break;
        }
        default:
            return false;
    }

    uint32_t hclk = sysclk / ahb_div[(cfgr & RCC_CFGR_HPRE_Msk) >> RCC_CFGR_HPRE_Pos];

    out->sysclk_hz = sysclk;
    out->hclk_hz = hclk;
    out->apb1_hz = hclk / apb_div[(cfgr & RCC_CFGR_PPRE1_Msk) >> RCC_CFGR_PPRE1_Pos];
    out->apb2_hz = hclk / apb_div[(cfgr & RCC_CFGR_PPRE2_Msk) >> RCC_CFGR_PPRE2_Pos];

    return true;
}

RCC_CONFIG_STATUS rcc_config_verify(const RCC_Config *config, RCC_Clocks *out) {

    if (config == nullptr || out == nullptr) {
        return RCC_CONFIG_NULL;
    }

    if (config->hse_hz == 0) {
        return RCC_CONFIG_HSE_ZERO;
    }

    if (config->pllm < 2 || config->pllm > 63) {
        return RCC_CONFIG_PLLM_RANGE;
    }

    if (config->plln < 50 || config->plln > 432) {
        return RCC_CONFIG_PLLN_RANGE;
    }

    if (config->pllp != 2 && config->pllp != 4 && config->pllp != 6 && config->pllp != 8) {
        return RCC_CONFIG_PLLP_INVALID;
    }

    uint32_t vco_input = config->hse_hz / config->pllm;

    // only 2 is recommended for PLL to reduce jitter
    if (vco_input < 1000000u || vco_input > 2000000u) {
        return RCC_CONFIG_VCO_IN_RANGE;
    }

    uint32_t vco_output = vco_input * config->plln;

    if (vco_output < 100000000u || vco_output > 432000000u) {
        return RCC_CONFIG_VCO_OUT_RANGE;
    }

    uint32_t sys_clock = vco_output / config->pllp;

    if (sys_clock > 180000000u) {
        return RCC_CONFIG_SYSCLK_TOO_HIGH;
    }

    switch (config->ahb_div) {
        case 1: case 2: case 4: case 8: case 16:
        case 64: case 128: case 256: case 512: break;
        default: return RCC_CONFIG_AHB_DIV_INVALID;
    }

    uint32_t h_clock = sys_clock / config->ahb_div;

    switch (config->apb1_div) {
        case 1: case 2: case 4: case 8: case 16: break;
        default: return RCC_CONFIG_APB1_DIV_INVALID;
    }

    switch (config->apb2_div) {
        case 1: case 2: case 4: case 8: case 16: break;
        default: return RCC_CONFIG_APB2_DIV_INVALID;
    }

    uint32_t apb1_clock = h_clock / config->apb1_div;

    if (apb1_clock > 45000000u) {
        return RCC_CONFIG_APB1_TOO_HIGH;
    }

    uint32_t apb2_clock = h_clock / config->apb2_div;

    if (apb2_clock > 90000000u) {
        return RCC_CONFIG_APB2_TOO_HIGH;
    }

    out->hclk_hz = h_clock;
    out->sysclk_hz = sys_clock;
    out->apb1_hz = apb1_clock;
    out->apb2_hz = apb2_clock;

    return RCC_CONFIG_OK;
}

// Divider -> register code. The config is validated before these are called.
static uint32_t ahb_code(uint32_t div) {
    switch (div) {
        case 2u:   return 8u;
        case 4u:   return 9u;
        case 8u:   return 10u;
        case 16u:  return 11u;
        case 64u:  return 12u;
        case 128u: return 13u;
        case 256u: return 14u;
        case 512u: return 15u;
        default:   return 0u;   // /1
    }
}

static uint32_t apb_code(uint32_t div) {
    switch (div) {
        case 2u:  return 4u;
        case 4u:  return 5u;
        case 8u:  return 6u;
        case 16u: return 7u;
        default:  return 0u;    // /1
    }
}

RCC_INIT_STATUS_CODE rcc_clock_init(
    RCC_TypeDef *rcc,
    FLASH_TypeDef *flash,
    PWR_TypeDef *pwr,
    const RCC_Config *config,
    RCC_Clocks *out
) {
    if (rcc == nullptr || flash == nullptr || pwr == nullptr || config == nullptr || out == nullptr) {
        return RCC_CONFIG_INVALID;
    }

    RCC_Clocks target;

    if (rcc_config_verify(config, &target) != RCC_CONFIG_OK) {
        return RCC_CONFIG_INVALID;
    }

    bool result;

    rcc->APB1ENR |= RCC_APB1ENR_PWREN;
    pwr->CR |= PWR_CR_VOS_Msk;

    if (target.hclk_hz > 168000000u) {
        pwr->CR |= PWR_CR_ODEN_Msk;

        result = common_wait_for(&pwr->CSR, PWR_CSR_ODRDY_Msk, PWR_CSR_ODRDY_Msk, COMMON_WAIT_DEFAULT);

        if (!result) {
            return RCC_PWR_CSR_ODRDY_NOT_READY;
        }

        pwr->CR |= PWR_CR_ODSWEN_Msk;

        result  = common_wait_for(&pwr->CSR, PWR_CSR_ODSWRDY_Msk, PWR_CSR_ODSWRDY_Msk, COMMON_WAIT_DEFAULT);

        if (!result) {
            return RCC_PWR_CSR_ODSWRDY_NOT_READY;
        }

    }

    rcc->CR |= RCC_CR_HSEBYP;
    rcc->CR |= RCC_CR_HSEON;

    result = common_wait_for(&rcc->CR, RCC_CR_HSERDY, RCC_CR_HSERDY, COMMON_WAIT_DEFAULT);

    if (!result) {
        return RCC_CR_HSERDY_NOT_READY;
    }

    uint32_t latency = ((target.hclk_hz - 1u) / 30000000u) << FLASH_ACR_LATENCY_Pos;

    flash->ACR &= ~FLASH_ACR_LATENCY_Msk;
    flash->ACR |= (
        latency
        | FLASH_ACR_PRFTEN
        | FLASH_ACR_ICEN
        | FLASH_ACR_DCEN
    );

    result = common_wait_for(&flash->ACR, FLASH_ACR_LATENCY_Msk, latency, COMMON_WAIT_DEFAULT);

    if (!result) {
        return RCC_FLASH_ACR_LATENCY_NOT_SET;
    }

    rcc->CFGR &= ~RCC_CFGR_HPRE_Msk;
    rcc->CFGR |= (ahb_code(config->ahb_div) << RCC_CFGR_HPRE_Pos);
    rcc->CFGR &= ~RCC_CFGR_PPRE1_Msk;
    rcc->CFGR |= (apb_code(config->apb1_div) << RCC_CFGR_PPRE1_Pos);
    rcc->CFGR &= ~RCC_CFGR_PPRE2_Msk;
    rcc->CFGR |= (apb_code(config->apb2_div) << RCC_CFGR_PPRE2_Pos);

    rcc->PLLCFGR &= ~(RCC_PLLCFGR_PLLM_Msk);
    rcc->PLLCFGR |= config->pllm << RCC_PLLCFGR_PLLM_Pos;
    rcc->PLLCFGR &= ~(RCC_PLLCFGR_PLLN_Msk);
    rcc->PLLCFGR |= config->plln << RCC_PLLCFGR_PLLN_Pos;
    rcc->PLLCFGR &= ~RCC_PLLCFGR_PLLP_Msk;
    rcc->PLLCFGR |= (config->pllp / 2u - 1u) << RCC_PLLCFGR_PLLP_Pos;
    rcc->PLLCFGR |= RCC_PLLCFGR_PLLSRC_HSE;

    rcc->CR |= RCC_CR_PLLON;

    result = common_wait_for(&rcc->CR, RCC_CR_PLLRDY, RCC_CR_PLLRDY, COMMON_WAIT_DEFAULT);
    if (!result) {
        return RCC_CR_PLLRDY_NOT_READY;
    }

    rcc->CFGR &= ~(RCC_CFGR_SW_Msk);
    rcc->CFGR |= RCC_CFGR_SW_PLL;

    result = common_wait_for(&rcc->CFGR, RCC_CFGR_SWS_Msk, RCC_CFGR_SWS_PLL, COMMON_WAIT_DEFAULT);
    if (!result) {
        return RCC_CFGR_SW_NOT_READY;
    }

    // report what the registers really say, not what we asked for
    if (!rcc_clocks_read(rcc, config->hse_hz, out)) {
        return RCC_CFGR_SW_NOT_READY;
    }

    return RCC_OK;
}

void rcc_enable_tim2(RCC_TypeDef *rcc) {
    rcc->APB1ENR |= RCC_APB1ENR_TIM2EN;
}

void rcc_enable_dma1(RCC_TypeDef *rcc) {
    rcc->AHB1ENR |= RCC_AHB1ENR_DMA1EN;
}

void rcc_enable_dma2(RCC_TypeDef *rcc) {
    rcc->AHB1ENR |= RCC_AHB1ENR_DMA2EN;
}

void rcc_enable_adc1(RCC_TypeDef *rcc) {
    rcc->APB2ENR |= RCC_APB2ENR_ADC1EN;
}

void rcc_enable_adc2(RCC_TypeDef *rcc) {
    rcc->APB2ENR |= RCC_APB2ENR_ADC2EN;
}

void rcc_enable_tim8(RCC_TypeDef *rcc) {
    rcc->APB2ENR |= RCC_APB2ENR_TIM8EN;
}
