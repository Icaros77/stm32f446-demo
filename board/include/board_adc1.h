//
// Created by ateco on 14/12/2026.
//

#ifndef BLINK_BOARD_ADC1_H
#define BLINK_BOARD_ADC1_H

#include "adc.h"
#include "board.h"
#include "rcc.h"

// One channel to use: its number, and how long it is sampled. The board knows which pin a channel
// is on (a fact of the chip); the caller knows what is connected to it, and so how long the
// signal needs to settle.
typedef struct {
    uint8_t channel;                // 0 .. 15: the pins PA0..PA7, PB0, PB1, PC0..PC5; 17 and 18: internal
    ADC_SAMPLE_TIME sample_time;
} Board_Adc_Channel;

typedef struct {
    Adc_Config adc;                 // the resolution
    ADC_PRESCALER prescaler;        // the ADC clock is the APB2 clock divided by this; 36 MHz at most
    const Board_Adc_Channel *channels;
    uint8_t channel_count;          // 0 when there is nothing to prepare (then `channels` may be null)
} Board_Adc1_Config;

// ADC1 and the channels it is to read. Fills the caller's `out`; board keeps no state. In order:
//   the ADC1 clock; for each channel with a pin the clock of its port, and the pin in analog mode;
//   the divider of the shared block; the ADC itself; the sampling time of each channel.
// The internal channels (17: VREFINT, 18: the temperature sensor and VBAT) need no pin, and the
// driver holds them to the datasheet minimum: a time that is too short for them is refused.
// They are not switched on here: the application chooses which it reads (adc_internal_select) and
// waits for it to start. The ADC converts only when asked, so there is no interrupt to enable.
//
// Nothing is touched, and ADC1 stays free, when `config` has a channel this chip does not have
// (16, over 18, and 19 and up) or a null `channels` with a count: BOARD_ERR_ADC1 with code
// ADC_ERR_CONFIG for the channel, 0 for the null. `out` is only written on BOARD_OK. ADC1 is
// given away once: a second call answers BOARD_ERR_TAKEN (code BOARD_ADC1) and touches nothing;
// a step the adc driver refused gives it back and is BOARD_ERR_ADC1 with the ADC_STATUS as code.
[[nodiscard]]
Board_Result_t board_adc1_init(Adc_t *out, const RCC_Clocks *clocks, const Board_Adc1_Config *config);

// Hands ADC1 back, so it can be taken again. Only the claim: the caller is done with the handle.
void board_adc1_release(void);

#endif //BLINK_BOARD_ADC1_H
