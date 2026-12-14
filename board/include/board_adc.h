//
// Created by ateco on 14/12/2026.
//

#ifndef BLINK_BOARD_ADC_H
#define BLINK_BOARD_ADC_H

#include <stdint.h>

#include "adc.h"

// One channel to use: its number, and how long it is sampled. The board knows which pin a channel
// is on (a fact of the chip); the caller knows what is connected to it, and so how long the
// signal needs to settle. Shared by the ADC1 and ADC2 wiring.
typedef struct {
    uint8_t channel;                // 0 .. 15: the pins PA0..PA7, PB0, PB1, PC0..PC5; 17 and 18: internal (ADC1 only)
    ADC_SAMPLE_TIME sample_time;
} Board_Adc_Channel;

#endif //BLINK_BOARD_ADC_H
