//
// Created by ateco on 14/12/2026.
//

#include "board_adc2_scan.h"
#include "board_adc_internal.h"
#include "board_dma2.h"
#include "board_internal.h"
#include "pwm.h"

#include <stdatomic.h>

constexpr uint8_t STREAM = 2u;                  // DMA2 stream 2 on channel 1 serves ADC2 (RM0390)
constexpr uint8_t ADC2_CHANNEL = 1u;

// Half and full: the reader counts the laps of the circular buffer with them
constexpr uint32_t IRQS = DMA_IRQ_HALF_TRANSFER | DMA_IRQ_TRANSFER_COMPLETE | DMA_IRQ_TRANSFER_ERROR;

static const Dma_Config stream_config = {
    .channel = ADC2_CHANNEL,
    .direction = DMA_DIR_PERIPHERAL_TO_MEMORY,
    .circular = true,
    .priority = DMA_PRIORITY_HIGH,              // a sample the stream is late for is an overrun
    .irq = IRQS,
    .data_size = DMA_SIZE_16BIT,                // the result register is a half-word
};

// static storage is a clear flag: nobody has taken ADC2 yet. TIM8 has no claim of its own: this is its
// only user, so whoever holds ADC2 here holds TIM8. A second user of TIM8 would give it one.
static atomic_flag taken;

[[nodiscard]]
static bool arguments_are_complete(const Board_Adc2_Scan_t *out, const RCC_Clocks *clocks, const Board_Adc2_Scan_Config *config) {
    return out != nullptr && clocks != nullptr && config != nullptr && config->channels != nullptr;
}

// What this call took, back: ADC2 always, the stream when it got that far
static void give_back(const bool stream_taken) {

    if (stream_taken) {
        board_dma2_stream_release(STREAM);
    }

    atomic_flag_clear(&taken);
}

// ADC2 from its clock to the scan mode; the first driver status that is not ADC_OK
[[nodiscard]]
static Adc_Result_t bring_up_adc(Board_Adc2_Scan_t *out, const RCC_Clocks *clocks, const Board_Adc2_Scan_Config *config) {
    uint8_t sequence[ADC_SEQUENCE_MAX];

    rcc_enable_adc2(RCC);

    for (uint8_t i = 0u; i < config->channel_count; i++) {
        board_adc_pin_analog(config->channels[i].channel);
        sequence[i] = config->channels[i].channel;
    }

    auto const verified = adc_common_verify(ADC, config->prescaler, clocks->apb2_hz);

    if (verified.status != ADC_OK) {
        return verified;
    }

    auto const init = adc_init(&out->adc, ADC2, ADC, &config->adc, clocks->apb2_hz);

    if (init.status != ADC_OK) {
        return init;
    }

    auto const times = board_adc_sample_times(&out->adc, config->channels, config->channel_count);

    if (times.status != ADC_OK) {
        return times;
    }

    auto const sequenced = adc_sequence(&out->adc, sequence, config->channel_count);

    if (sequenced.status != ADC_OK) {
        return sequenced;
    }

    return adc_scan_config(&out->adc, ADC_TRIGGER_TIM8_TRGO);
}

Board_Result_t board_adc2_scan_init(Board_Adc2_Scan_t *out, const RCC_Clocks *clocks, const Board_Adc2_Scan_Config *config) {

    if (!arguments_are_complete(out, clocks, config)) {
        return RESULT_FAILED(BOARD_ERR_ADC2, 0u);
    }

    if (config->channel_count == 0u || config->channel_count > ADC_SEQUENCE_MAX ||
        !board_adc_channels_exist(config->channels, config->channel_count, false)) {
        return RESULT_FAILED(BOARD_ERR_ADC2, ADC_ERR_CONFIG);
    }

    if (atomic_flag_test_and_set(&taken)) {
        return RESULT_FAILED(BOARD_ERR_TAKEN, BOARD_ADC2);
    }

    auto const adc = bring_up_adc(out, clocks, config);

    if (adc.status != ADC_OK) {
        give_back(false);
        return RESULT_FAILED(BOARD_ERR_ADC2, adc.status);
    }

    auto const taken_stream = board_dma2_stream_init(&out->stream, STREAM, &stream_config);

    if (taken_stream.status != BOARD_OK) {
        give_back(false);
        return taken_stream;
    }

    rcc_enable_tim8(RCC);

    // TIM8 is on APB2, which is divided, so its clock is twice that of the bus
    const uint32_t timer_clock_hz = pwm_timer_clock_hz(clocks->hclk_hz, clocks->apb2_hz);
    auto const timer = timer_trigger_init(&out->timer, TIM8, timer_clock_hz, config->sample_rate_hz);

    if (timer != TIMER_TRIGGER_OK) {
        give_back(true);
        return RESULT_FAILED(BOARD_ERR_TIMER, timer);
    }

    auto const paired = adc_dma_init(&out->pair, &out->adc, &out->stream);

    if (paired.status != ADC_DMA_OK) {
        give_back(true);
        return RESULT_FAILED(BOARD_ERR_ADC_DMA, paired.status);
    }

    return RESULT_OK();
}

void board_adc2_scan_release(void) {
    give_back(true);
}
