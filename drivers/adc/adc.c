//
// Created by ateco on 14/12/2026.
//

#include "adc.h"
#include "common.h"

#define RESULT_OK(op) ((Adc_Result_t){ .operation = (op) })
#define RESULT_FAILED(op, failed_status, detail) ((Adc_Result_t){ \
    .status = (failed_status), .operation = (op), .code = (uint32_t)(detail), .line = __LINE__ \
})

// Cycles of each ADC_SAMPLE_TIME, in order
static const uint16_t sample_cycles[] = {3u, 15u, 28u, 56u, 84u, 112u, 144u, 480u};

constexpr uint8_t SAMPLE_TIME_COUNT = sizeof sample_cycles / sizeof sample_cycles[0];

uint32_t adc_clock_hz(const uint32_t pclk2_hz, const ADC_PRESCALER prescaler) {
    return pclk2_hz / (2u * ((uint32_t)prescaler + 1u));        // 2, 4, 6, 8
}

Adc_Result_t adc_common_init(ADC_Common_TypeDef *common, const ADC_PRESCALER prescaler, const uint32_t pclk2_hz) {

    if (common == nullptr) {
        return RESULT_FAILED(ADC_OP_COMMON_INIT, ADC_ERR_NULL, 0u);
    }

    if (prescaler > ADC_PRESCALER_DIV8) {
        return RESULT_FAILED(ADC_OP_COMMON_INIT, ADC_ERR_CONFIG, prescaler);
    }

    const uint32_t clock = adc_clock_hz(pclk2_hz, prescaler);

    if (clock > ADC_CLOCK_MAX_HZ) {
        return RESULT_FAILED(ADC_OP_COMMON_INIT, ADC_ERR_CONFIG, clock);
    }

    common->CCR = (common->CCR & ~(uint32_t)ADC_CCR_ADCPRE_Msk) | ((uint32_t)prescaler << ADC_CCR_ADCPRE_Pos);

    return RESULT_OK(ADC_OP_COMMON_INIT);
}

Adc_Result_t adc_internal_select(ADC_Common_TypeDef *common, const uint8_t channels) {

    constexpr uint8_t known = ADC_INTERNAL_TEMPERATURE | ADC_INTERNAL_VREFINT | ADC_INTERNAL_VBAT;

    if (common == nullptr) {
        return RESULT_FAILED(ADC_OP_INTERNAL, ADC_ERR_NULL, 0u);
    }

    if ((channels & ~known) != 0u) {
        return RESULT_FAILED(ADC_OP_INTERNAL, ADC_ERR_CONFIG, channels);
    }

    // the temperature sensor and VBAT are the same input, channel 18
    if ((channels & ADC_INTERNAL_TEMPERATURE) != 0u && (channels & ADC_INTERNAL_VBAT) != 0u) {
        return RESULT_FAILED(ADC_OP_INTERNAL, ADC_ERR_CONFIG, channels);
    }

    uint32_t ccr = common->CCR & ~(uint32_t)(ADC_CCR_TSVREFE_Msk | ADC_CCR_VBATE_Msk);

    // one switch for the temperature sensor and VREFINT
    if ((channels & (ADC_INTERNAL_TEMPERATURE | ADC_INTERNAL_VREFINT)) != 0u) {
        ccr |= ADC_CCR_TSVREFE_Msk;
    }

    if ((channels & ADC_INTERNAL_VBAT) != 0u) {
        ccr |= ADC_CCR_VBATE_Msk;
    }

    common->CCR = ccr;

    return RESULT_OK(ADC_OP_INTERNAL);
}

Adc_Result_t adc_sample_time_for(const uint32_t min_ns, const uint32_t adc_hz, ADC_SAMPLE_TIME *out) {

    if (out == nullptr || adc_hz == 0u) {
        return RESULT_FAILED(ADC_OP_SAMPLE_TIME, ADC_ERR_NULL, 0u);
    }

    // cycles = ceil(min_ns * adc_hz / 1e9): rounded up, a time that is too short is a wrong reading
    const uint64_t needed = ((uint64_t)min_ns * adc_hz + 999999999u) / 1000000000u;

    for (uint8_t i = 0u; i < SAMPLE_TIME_COUNT; i++) {
        if (sample_cycles[i] >= needed) {
            *out = (ADC_SAMPLE_TIME)i;
            return RESULT_OK(ADC_OP_SAMPLE_TIME);
        }
    }

    return RESULT_FAILED(ADC_OP_SAMPLE_TIME, ADC_ERR_CONFIG, needed);
}

Adc_Result_t adc_init(Adc_t *out, ADC_TypeDef *regs, const Adc_Config *config) {

    if (out == nullptr || regs == nullptr || config == nullptr) {
        return RESULT_FAILED(ADC_OP_INIT, ADC_ERR_NULL, 0u);
    }

    if (config->resolution > ADC_RES_6BIT) {
        return RESULT_FAILED(ADC_OP_INIT, ADC_ERR_CONFIG, config->resolution);
    }

    regs->CR1 = (uint32_t)config->resolution << ADC_CR1_RES_Pos;
    regs->CR2 = ADC_CR2_ADON_Msk;

    out->regs = regs;
    out->config = *config;

    return RESULT_OK(ADC_OP_INIT);
}

Adc_Result_t adc_sample_time(Adc_t *adc, const uint8_t channel, const ADC_SAMPLE_TIME time) {

    if (adc == nullptr) {
        return RESULT_FAILED(ADC_OP_SAMPLE_TIME, ADC_ERR_NULL, 0u);
    }

    if (channel > ADC_CHANNEL_MAX || time > ADC_SAMPLE_480_CYCLES) {
        return RESULT_FAILED(ADC_OP_SAMPLE_TIME, ADC_ERR_CONFIG, channel > ADC_CHANNEL_MAX ? channel : time);
    }

    // channels 0..9 are in SMPR2, 10..18 in SMPR1, three bits each
    volatile uint32_t *reg = channel < 10u ? &adc->regs->SMPR2 : &adc->regs->SMPR1;
    const uint32_t shift = 3u * (uint32_t)(channel < 10u ? channel : channel - 10u);

    *reg = (*reg & ~(0x7u << shift)) | ((uint32_t)time << shift);

    return RESULT_OK(ADC_OP_SAMPLE_TIME);
}

Adc_Result_t adc_sequence(Adc_t *adc, const uint8_t *channels, const uint8_t count) {

    if (adc == nullptr || channels == nullptr) {
        return RESULT_FAILED(ADC_OP_SEQUENCE, ADC_ERR_NULL, 0u);
    }

    if (count == 0u || count > ADC_SEQUENCE_MAX) {
        return RESULT_FAILED(ADC_OP_SEQUENCE, ADC_ERR_CONFIG, count);
    }

    // SQ1..SQ6 in SQR3, SQ7..SQ12 in SQR2, SQ13..SQ16 in SQR1, five bits each
    uint32_t sqr[3] = {0u, 0u, 0u};

    for (uint8_t i = 0u; i < count; i++) {
        if (channels[i] > ADC_CHANNEL_MAX) {
            return RESULT_FAILED(ADC_OP_SEQUENCE, ADC_ERR_CONFIG, channels[i]);
        }

        sqr[2u - i / 6u] |= (uint32_t)channels[i] << (5u * (i % 6u));
    }

    // SQR1 also holds the length, as the number of conversions minus one
    adc->regs->SQR1 = sqr[0] | ((uint32_t)(count - 1u) << ADC_SQR1_L_Pos);
    adc->regs->SQR2 = sqr[1];
    adc->regs->SQR3 = sqr[2];

    return RESULT_OK(ADC_OP_SEQUENCE);
}

void adc_start(Adc_t *adc) {
    adc->regs->SR = 0u;                 // the flags clear by writing 0
    adc->regs->CR2 |= ADC_CR2_SWSTART_Msk;
}

uint32_t adc_flags(const Adc_t *adc) {
    return adc->regs->SR;
}

uint16_t adc_read(Adc_t *adc) {
    return (uint16_t)(adc->regs->DR & 0xFFFFu);
}

Adc_Result_t adc_convert(Adc_t *adc, const uint8_t channel, uint16_t *out, const uint32_t countdown) {

    if (adc == nullptr || out == nullptr) {
        return RESULT_FAILED(ADC_OP_CONVERT, ADC_ERR_NULL, 0u);
    }

    auto const sequenced = adc_sequence(adc, &channel, 1u);

    if (sequenced.status != ADC_OK) {
        return RESULT_FAILED(ADC_OP_CONVERT, sequenced.status, sequenced.code);
    }

    adc_start(adc);

    if (!common_wait_for(&adc->regs->SR, ADC_SR_EOC_Msk, ADC_SR_EOC_Msk, countdown)) {
        return RESULT_FAILED(ADC_OP_CONVERT, ADC_ERR_TIMEOUT, adc->regs->SR);
    }

    const uint32_t flags = adc->regs->SR;

    if ((flags & ADC_SR_OVR_Msk) != 0u) {
        return RESULT_FAILED(ADC_OP_CONVERT, ADC_ERR_OVERRUN, flags);
    }

    *out = adc_read(adc);

    return RESULT_OK(ADC_OP_CONVERT);
}
