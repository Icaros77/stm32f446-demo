//
// Created by ateco on 14/12/2026.
//

#ifndef BLINK_BOARD_ADC2_SCAN_H
#define BLINK_BOARD_ADC2_SCAN_H

#include "adc.h"
#include "adc_dma.h"
#include "board.h"
#include "board_adc.h"
#include "dma.h"
#include "rcc.h"
#include "timer_trigger.h"

// A stream of samples: ADC2 reads a list of pins at a fixed rate, with no software in the way.
//
//   TIM8 (every period: TRGO) -> ADC2 (scan, one pass of the list) -> DMA2 stream 2 -> the caller's buffer
//
// ADC2 and not ADC1, because ADC1 is the one that reads the internal channels once a second
// (adc_monitor), and an ADC does one sequence at a time: a scan that never stops would be broken
// by every one of those reads. They share the pins, the divider and nothing else.

typedef struct {
    Adc_Config adc;                     // the resolution
    ADC_PRESCALER prescaler;            // what the shared divider has to be already: see the init
    const Board_Adc_Channel *channels;  // the sequence, in this order: 1 to 16 pins (0 to 15), no internal channels
    uint8_t channel_count;
    uint32_t sample_rate_hz;            // passes of the list per second; also how often each channel is read
} Board_Adc2_Scan_Config;

// The parts, built where they are: `pair` points at `adc` and `stream`, so this is not to be
// copied or moved once the init has made it.
typedef struct {
    Adc_t adc;
    Dma_t stream;
    Timer_Trigger_t timer;
    Adc_Dma_t pair;
} Board_Adc2_Scan_t;

// Brings up the whole path and starts none of it: the caller starts the scan with adc_dma_start and
// then the timer (timer_trigger_start), so the stream and the requests are ready before the first
// edge. The parts of the config the board decides: DMA2 stream 2 on channel 1, 16-bit items,
// circular, the half, full and error interrupts (what a dma_ring needs; the NVIC line is enabled),
// TIM8 as the trigger, a rising edge of its TRGO. In order:
//   the ADC2 clock; for each channel the clock of its port and the pin in analog mode;
//   the check of the shared divider; the ADC; the sampling time of each channel; the sequence; scan
//   mode with the TIM8 trigger; the DMA stream; the TIM8 clock and its period; the pairing.
//
// The shared divider (the ADCPRE field of CCR) is NOT set here: the first ADC brought up sets it
// (board_adc1_init), and this one only checks that it is what `config->prescaler` says, so it cannot
// change the clock of an ADC that is already running. BOARD_ERR_ADC2 with ADC_ERR_CONFIG when it is
// not, which is also what bringing this one up first gives (the field still holds its reset value).
//
// Nothing is touched, and nothing is claimed, when the arguments are bad (a channel that is not a
// pin, a count of 0 or over 16, a null pointer): BOARD_ERR_ADC2, code ADC_ERR_CONFIG for the
// channels and 0 for the rest. ADC2 and the stream are each given away once (TIM8 goes with ADC2:
// nothing else uses it): BOARD_ERR_TAKEN with the BOARD_PERIPHERAL as code, and what this call took
// before is given back.
// A step that fails later gives back everything too: BOARD_ERR_ADC2 (the ADC_STATUS),
// BOARD_ERR_DMA (the stream, as board_dma2 reports it), BOARD_ERR_TIMER (the TIMER_TRIGGER_STATUS)
// or BOARD_ERR_ADC_DMA (the ADC_DMA_STATUS). The contents of `out` mean something only on BOARD_OK.
[[nodiscard]]
Board_Result_t board_adc2_scan_init(Board_Adc2_Scan_t *out, const RCC_Clocks *clocks, const Board_Adc2_Scan_Config *config);

// Hands back ADC2 (and with it TIM8) and the stream, so they can be taken again. Only the claims: the scan is
// stopped by the caller first (adc_dma_stop, timer_trigger_stop).
void board_adc2_scan_release(void);

#endif //BLINK_BOARD_ADC2_SCAN_H
