//
// Created by ateco on 14/12/2026.
//

#include "board_adc_internal.h"
#include "board_internal.h"
#include "gpio.h"
#include "rcc.h"

constexpr uint8_t LAST_PIN_CHANNEL = 15u;       // channels 0..15 are on pins, 16 is not connected

// Does this chip have the channel
[[nodiscard]]
static bool channel_exists(const uint8_t channel, const bool internal_allowed) {

    if (channel <= LAST_PIN_CHANNEL) {
        return true;
    }

    return internal_allowed && (channel == ADC_CHANNEL_VREFINT || channel == ADC_CHANNEL_TEMPERATURE);
}

bool board_adc_channels_exist(const Board_Adc_Channel *channels, const uint8_t count, const bool internal_allowed) {

    for (uint8_t i = 0u; i < count; i++) {
        if (!channel_exists(channels[i].channel, internal_allowed)) {
            return false;
        }
    }

    return true;
}

// IN0..IN7 are PA0..PA7, IN8 and IN9 PB0 and PB1, IN10..IN15 PC0..PC5.
void board_adc_pin_analog(const uint8_t channel) {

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

Adc_Result_t board_adc_sample_times(Adc_t *adc, const Board_Adc_Channel *channels, const uint8_t count) {

    for (uint8_t i = 0u; i < count; i++) {
        auto const result = adc_sample_time(adc, channels[i].channel, channels[i].sample_time);

        if (result.status != ADC_OK) {
            return result;
        }
    }

    return (Adc_Result_t){.status = ADC_OK};
}
