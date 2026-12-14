//
// Created by ateco on 14/12/2026.
//

#ifndef BLINK_ADC_DMA_H
#define BLINK_ADC_DMA_H

#include <stdbool.h>
#include <stdint.h>

#include "adc.h"
#include "dma.h"

// SKETCH: written to be looked at, not tested yet.
//
// An ADC paired with the DMA stream that empties its data register. As uart_dma does for the
// UART: the two drivers below know nothing of each other, and this is where they meet, in the
// order that works. The samples go into a circular buffer of 16-bit items that the caller owns;
// what to do with them (rings, levels, packets) is for whoever reads it, with a dma_ring.
//
// A FRAME is one pass of the sequence: one sample per channel, in the order of adc_sequence. The
// stream does not know about frames; it writes items one after the other and wraps around at the
// end of the buffer. For channel k to stay in slot k after every lap, the buffer has to hold a
// whole number of frames: adc_dma_start refuses a size that is not a multiple of the sequence
// length. With the buffer a power of two (a dma_ring needs that), the sequence length has to be
// 1, 2, 4, 8 or 16: to read three channels, repeat one in the sequence.
//
// Which stream and which channel serve ADC1 is board's (DMA2, stream 0 or 4, channel 0); what
// starts the sequence is the trigger set with adc_scan_config (the timer is another driver).

typedef enum : uint8_t {
    ADC_DMA_OK = 0u,
    ADC_DMA_ERR_NULL,
    ADC_DMA_ERR_CONFIG,         // the stream is not set up for this; `code` is a set of ADC_DMA_BAD_*
    ADC_DMA_ERR_SEQUENCE,       // no sequence set yet, or a buffer that is not a whole number of frames
    ADC_DMA_ERR_BUSY,           // the stream is still running
    ADC_DMA_ERR_NOT_STARTED,    // adc_dma_recover before there was a start to repeat
    ADC_DMA_ERR_DMA,            // the dma driver refused; `code` is its status
} ADC_DMA_STATUS;

typedef enum : uint8_t {
    ADC_DMA_OP_INIT = 0u,
    ADC_DMA_OP_START,
    ADC_DMA_OP_STOP,
    ADC_DMA_OP_RECOVER,
} ADC_DMA_OP;

// What is wrong with the stream's config, as a set in the `code` of ADC_DMA_ERR_CONFIG
typedef enum : uint32_t {
    ADC_DMA_BAD_DIRECTION    = 1u << 0,     // the stream has to write memory
    ADC_DMA_BAD_NOT_CIRCULAR = 1u << 1,     // it has to wrap around by itself
    ADC_DMA_BAD_ITEM_SIZE    = 1u << 2,     // and move 16-bit items: the ADC result is a half-word
} ADC_DMA_BAD;

// status: the outcome. When it is not ADC_DMA_OK:
//   operation  which operation failed
//   code       ADC_DMA_ERR_CONFIG: a set of ADC_DMA_BAD_*
//              ADC_DMA_ERR_SEQUENCE: the sequence length (0 for none) or the buffer size
//              ADC_DMA_ERR_DMA: the DMA_STATUS the dma driver answered
//              0 otherwise
//   line       where in adc_dma.c it was decided
// `source` is left to the layer above, which knows what to call this driver in a log.
typedef struct {
    ADC_DMA_STATUS status;
    ADC_DMA_OP operation;
    uint32_t source;
    uint32_t code;
    uint32_t line;
} Adc_Dma_Result_t;

typedef struct {
    Adc_t *adc;
    Dma_t *stream;
    uint16_t *buffer;       // what the last adc_dma_start was given, for adc_dma_recover
    uint16_t items;
} Adc_Dma_t;

// Pairs `adc` with `stream` and checks the stream suits the job: peripheral to memory, circular,
// 16-bit items (ADC_DMA_ERR_CONFIG otherwise). Starts nothing and touches no register; `out` is
// only written on ADC_DMA_OK.
[[nodiscard]]
Adc_Dma_Result_t adc_dma_init(Adc_Dma_t *out, Adc_t *adc, Dma_t *stream);

// Starts the scan: `items` 16-bit samples into `buffer`, wrapping around at the end. The ADC has to
// have its sequence (adc_sequence) and its trigger (adc_scan_config) already. In this order: the
// stream, then the ADC's requests for it, and last the trigger, so no conversion is made before
// something is ready to take its result. The first sample then comes with the trigger's next edge.
// ADC_DMA_ERR_BUSY if the stream is already running; nothing is touched then.
[[nodiscard]]
Adc_Dma_Result_t adc_dma_start(Adc_Dma_t *dma, uint16_t *buffer, uint16_t items);

// The other way round: the trigger first (no new conversion), then the stream, and the requests
// last. A stream that does not stop (ADC_DMA_ERR_DMA, code DMA_ERR_TIMEOUT) leaves the requests on.
[[nodiscard]]
Adc_Dma_Result_t adc_dma_stop(Adc_Dma_t *dma);

// True if the ADC lost a result because the stream did not take it in time (the ADC's overrun
// flag). It does not clear the flag: that is adc_dma_recover's job, and an overrun that is not
// recovered from keeps showing.
//
// What an overrun does (RM0390, confirmed): the ADC refuses the rest of the transfer in progress and
// every later one: it raises no more DMA requests, and the stream waits for ever. Only turning the
// DMA requests off and on again, with the flag cleared, brings it back.
[[nodiscard]]
bool adc_dma_overrun_seen(const Adc_Dma_t *dma);

// Recovers from an overrun: the same as adc_dma_stop and then adc_dma_start with what the last start
// was given, which is exactly what is needed (the trigger off, the stream stopped, the requests off,
// the overrun and end-of-conversion flags cleared, then the requests back on, the stream restarted
// and the trigger armed). The scan starts again at the first slot of the buffer, so a frame that
// was cut in two is not continued: every channel is back in its own slot.
//
// The caller's counts start again too: a dma_ring on this stream has to be initialised again
// (dma_ring_init), and what it had not read yet is gone. Whoever does that also knows how much was
// lost, since it saw the overrun.
[[nodiscard]]
Adc_Dma_Result_t adc_dma_recover(Adc_Dma_t *dma);

#endif //BLINK_ADC_DMA_H
