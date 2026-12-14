//
// Created by ateco on 14/12/2026.
//

#include "board_adc1.h"
#include "board_adc_internal.h"
#include "board_internal.h"

#include <stdatomic.h>

// static storage is a clear flag: nobody has taken ADC1 yet
static atomic_flag taken;

Board_Result_t board_adc1_init(Adc_t *out, const RCC_Clocks *clocks, const Board_Adc1_Config *config) {

    if (out == nullptr || clocks == nullptr || config == nullptr ||
        (config->channels == nullptr && config->channel_count != 0u)) {
        return RESULT_FAILED(BOARD_ERR_ADC1, 0u);
    }

    if (!board_adc_channels_exist(config->channels, config->channel_count, true)) {
        return RESULT_FAILED(BOARD_ERR_ADC1, ADC_ERR_CONFIG);
    }

    if (atomic_flag_test_and_set(&taken)) {
        return RESULT_FAILED(BOARD_ERR_TAKEN, BOARD_ADC1);
    }

    rcc_enable_adc1(RCC);

    for (uint8_t i = 0u; i < config->channel_count; i++) {
        board_adc_pin_analog(config->channels[i].channel);
    }

    auto const common = adc_common_init(ADC, config->prescaler, clocks->apb2_hz);

    if (common.status != ADC_OK) {
        atomic_flag_clear(&taken);
        return RESULT_FAILED(BOARD_ERR_ADC1, common.status);
    }

    // everything on a local handle: `out` is only written when every step worked
    Adc_t adc;
    auto const init = adc_init(&adc, ADC1, ADC, &config->adc, clocks->apb2_hz);

    if (init.status != ADC_OK) {
        atomic_flag_clear(&taken);
        return RESULT_FAILED(BOARD_ERR_ADC1, init.status);
    }

    auto const times = board_adc_sample_times(&adc, config->channels, config->channel_count);

    if (times.status != ADC_OK) {
        atomic_flag_clear(&taken);
        return RESULT_FAILED(BOARD_ERR_ADC1, times.status);
    }

    *out = adc;

    return RESULT_OK();
}

void board_adc1_release(void) {
    atomic_flag_clear(&taken);
}
