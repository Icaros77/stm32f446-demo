//
// Created by ateco on 14/12/2026.
//

#include "board_adc1.h"
#include "board_internal.h"
#include "gpio.h"

#include <stdatomic.h>

// static storage is a clear flag: nobody has taken ADC1 yet
static atomic_flag taken;

constexpr uint8_t LAST_PIN_CHANNEL = 15u;       // channels 0..15 are on pins, 16 is not connected

// Does this chip have the channel
[[nodiscard]]
static bool channel_exists(const uint8_t channel) {
    return channel <= LAST_PIN_CHANNEL || channel == ADC_CHANNEL_VREFINT || channel == ADC_CHANNEL_TEMPERATURE;
}

[[nodiscard]]
static bool channels_exist(const Board_Adc_Channel *channels, const uint8_t count) {

    for (uint8_t i = 0u; i < count; i++) {
        if (!channel_exists(channels[i].channel)) {
            return false;
        }
    }

    return true;
}

// The pin of a channel with one: its port clock, then analog mode.
// IN0..IN7 are PA0..PA7, IN8 and IN9 PB0 and PB1, IN10..IN15 PC0..PC5.
static void pin_analog(const uint8_t channel) {

    if (channel > LAST_PIN_CHANNEL) {
        return;
    }

    if (channel < 8u) {
        rcc_enable_gpioa(RCC);
        gpio_set_analog(GPIOA, channel);
    } else if (channel < 10u) {
        rcc_enable_gpiob(RCC);
        gpio_set_analog(GPIOB, channel - 8u);
    } else {
        rcc_enable_gpioc(RCC);
        gpio_set_analog(GPIOC, channel - 10u);
    }
}

[[nodiscard]]
static Adc_Result_t set_sample_times(Adc_t *adc, const Board_Adc_Channel *channels, const uint8_t count) {

    for (uint8_t i = 0u; i < count; i++) {
        auto const result = adc_sample_time(adc, channels[i].channel, channels[i].sample_time);

        if (result.status != ADC_OK) {
            return result;
        }
    }

    return (Adc_Result_t){.status = ADC_OK};
}

Board_Result_t board_adc1_init(Adc_t *out, const RCC_Clocks *clocks, const Board_Adc1_Config *config) {

    if (out == nullptr || clocks == nullptr || config == nullptr ||
        (config->channels == nullptr && config->channel_count != 0u)) {
        return RESULT_FAILED(BOARD_ERR_ADC1, 0u);
    }

    if (!channels_exist(config->channels, config->channel_count)) {
        return RESULT_FAILED(BOARD_ERR_ADC1, ADC_ERR_CONFIG);
    }

    if (atomic_flag_test_and_set(&taken)) {
        return RESULT_FAILED(BOARD_ERR_TAKEN, BOARD_ADC1);
    }

    rcc_enable_adc1(RCC);

    for (uint8_t i = 0u; i < config->channel_count; i++) {
        pin_analog(config->channels[i].channel);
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

    auto const times = set_sample_times(&adc, config->channels, config->channel_count);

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
