//
// Created by ateco on 15/12/2026.
//

#ifndef BLINK_MIC_H
#define BLINK_MIC_H

#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "adc_dma.h"
#include "dma_ring.h"
#include "timer_trigger.h"

// A microphone as a stream of samples: the scan of one channel (adc_dma) paced by a timer
// (timer_trigger), landing in a circular buffer that a ring (dma_ring) follows. This is the layer
// that knows what the three are for together: the order they start and stop in, what an
// overrun or a stream error means (start again, count it), and how the samples are handed out.
//
// It takes the parts already made, as the board gives them (board_adc2_scan_init); it knows no pin, no
// clock and no stream number. What the samples mean (levels, packets) is for whoever reads them: the
// level maths are in mic_level.h and need none of this.
//
// Who calls what: the stream's interrupt handler calls mic_irq and nothing else. The main
// context calls the rest: mic_service now and then (every pass of the loop is fine) and
// mic_read as often as it wants the samples.

typedef enum : uint8_t {
    MIC_OK = 0u,
    MIC_ERR_NULL,
    MIC_ERR_RING,           // the stream cannot be followed by a ring; `code` is the ring's code
    MIC_ERR_RUNNING,        // it is already running
    MIC_ERR_ADC_DMA,        // the scan refused or did not stop; `code` is the ADC_DMA_STATUS
} MIC_STATUS;

typedef enum : uint8_t {
    MIC_OP_INIT = 0u,
    MIC_OP_START,
    MIC_OP_STOP,
    MIC_OP_SERVICE,
} MIC_OP;

// status: the outcome. When it is not MIC_OK:
//   operation  which operation failed
//   code       MIC_ERR_RING: the code of dma_ring_init (the size, or a set of DMA_RING_BAD_*)
//              MIC_ERR_ADC_DMA: the ADC_DMA_STATUS the scan answered
//              0 otherwise
//   line       where in mic.c it was decided
// `source` is left to the layer above, which knows what to call this in a log.
typedef struct {
    MIC_STATUS status;
    MIC_OP operation;
    uint32_t source;
    uint32_t code;
    uint32_t line;
} Mic_Result_t;

typedef struct {
    uint32_t dropped;       // samples lost, in all: laps of the buffer, and what a restart threw away
    uint32_t dma_errors;    // stream errors the interrupt saw
    uint32_t overruns;      // results the ADC lost because the stream was late
    uint32_t recoveries;    // restarts, after either of the two above
} Mic_Stats_t;

typedef struct {
    Adc_Dma_t *pair;
    Timer_Trigger_t *timer;
    uint16_t *buffer;
    uint16_t items;
    Dma_Ring ring;
    _Atomic bool restart_needed;    // the interrupt's: a stream error happened
    bool running;
    uint32_t dropped_before;        // lost before the last restart: the ring starts again at 0
    uint32_t dma_errors;            // written by the interrupt only
    uint32_t overruns;
    uint32_t recoveries;
} Mic_t;

// Pairs the scan and its timer with the buffer the samples go to, `items` of them. `items` has to
// be what a dma_ring follows (a power of two, from 2 to 32768) and the whole number of frames
// that adc_dma_start asks for; the stream has to suit a ring (circular, peripheral to memory, the
// half and full interrupts on: MIC_ERR_RING otherwise). Starts nothing and touches no register.
// `out` is only written on MIC_OK.
[[nodiscard]]
Mic_Result_t mic_init(Mic_t *out, Adc_Dma_t *pair, Timer_Trigger_t *timer, uint16_t *buffer, uint16_t items);

// Starts the samples. In this order: the ring from 0 (it has to be before the stream starts), the
// scan (the stream, the requests, the trigger armed), and last the timer, so the first
// edge finds everything ready. The counts keep their totals. MIC_ERR_RUNNING when it is running; a scan
// that refuses is MIC_ERR_ADC_DMA and leaves the timer stopped.
[[nodiscard]]
Mic_Result_t mic_start(Mic_t *mic);

// The other way round: the timer first (no more edges), then the scan. Stopping what is not
// running is fine and does nothing. A stream that does not stop is MIC_ERR_ADC_DMA, and it stays
// running as far as the mic is concerned, so the caller may try again.
[[nodiscard]]
Mic_Result_t mic_stop(Mic_t *mic);

// For the stream's interrupt handler, and nothing more: counts the halves of the buffer the stream
// finished (dma_ring_irq), and on a stream error counts it and asks for a restart. Nothing
// here may wait: the restart is done by mic_service. Safe with a null mic.
void mic_irq(Mic_t *mic);

// The mic's upkeep, for the main loop. If the ADC lost a result (the stream was late: after that it
// refuses every request until it is started again) or the stream had an error, it counts it, throws
// away what was unread (added to `dropped`) and starts again from the first slot of the buffer, which
// is stop, ring from 0, start. Does nothing when nothing happened, or when it is not running.
// adc_dma_recover is not used: it would start the stream before the ring is back at 0.
// A restart that cannot stop the stream is MIC_ERR_ADC_DMA and is tried again at the next call;
// one that cannot start leaves the mic stopped (mic_start tries again).
[[nodiscard]]
Mic_Result_t mic_service(Mic_t *mic);

// How many samples are waiting, at most `items`.
[[nodiscard]]
uint32_t mic_available(Mic_t *mic);

// Copies up to `max` of the oldest waiting samples into `out`, in the order they were taken, and marks them read.
// Returns how many. The buffer is read where the stream writes: a reader that falls a whole
// buffer behind loses samples (counted in `dropped`), it does not block the stream.
[[nodiscard]]
size_t mic_read(Mic_t *mic, uint16_t *out, size_t max);

// The totals, including what the ring has lost since the last restart. A null `mic` or `out` leaves `out` alone.
void mic_stats(const Mic_t *mic, Mic_Stats_t *out);

#endif //BLINK_MIC_H
