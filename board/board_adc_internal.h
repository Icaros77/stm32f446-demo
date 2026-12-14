//
// Created by ateco on 14/12/2026.
//

#ifndef BLINK_BOARD_ADC_INTERNAL_H
#define BLINK_BOARD_ADC_INTERNAL_H

#include <stdbool.h>
#include <stdint.h>

#include "board_adc.h"

// What the ADC wirings (board_adc1.c, board_adc2_scan.c) share: the channel-to-pin map of the chip
// and the loops over a list of channels. For the board .c files only, like board_internal.h.

// Do all of these channels exist on this chip? Pins 0..15 always; the internal channels (17 and
// 18) only when `internal_allowed`: they belong to ADC1.
[[nodiscard]]
bool board_adc_channels_exist(const Board_Adc_Channel *channels, uint8_t count, bool internal_allowed);

// The pin of a channel that has one: its port clock, then analog mode. Nothing for 16 and up.
void board_adc_pin_analog(uint8_t channel);

// The sampling time of each channel, stopping at the first the driver refuses.
[[nodiscard]]
Adc_Result_t board_adc_sample_times(Adc_t *adc, const Board_Adc_Channel *channels, uint8_t count);

#endif //BLINK_BOARD_ADC_INTERNAL_H
