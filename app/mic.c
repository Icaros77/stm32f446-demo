//
// Created by ateco on 15/12/2026.
//

#include "mic.h"

#define RESULT_OK(op) ((Mic_Result_t){ .operation = (op) })
#define RESULT_FAILED(op, failed_status, detail) ((Mic_Result_t){ \
    .status = (failed_status), .operation = (op), .code = (uint32_t)(detail), .line = __LINE__ \
})

Mic_Result_t mic_init(Mic_t *out, Adc_Dma_t *pair, Timer_Trigger_t *timer, uint16_t *buffer, const uint16_t items) {

    if (out == nullptr || pair == nullptr || pair->stream == nullptr || timer == nullptr || buffer == nullptr) {
        return RESULT_FAILED(MIC_OP_INIT, MIC_ERR_NULL, 0u);
    }

    // checks the size and the stream; the ring is made again at every start
    Dma_Ring ring;
    auto const watched = dma_ring_init(&ring, pair->stream, items);

    if (watched.status != DMA_RING_OK) {
        return RESULT_FAILED(MIC_OP_INIT, MIC_ERR_RING, watched.code);
    }

    *out = (Mic_t){
        .pair = pair,
        .timer = timer,
        .buffer = buffer,
        .items = items,
        .ring = ring,
    };

    return RESULT_OK(MIC_OP_INIT);
}

// Ring from 0, then the scan, then the timer: the shared part of a start and of a restart
[[nodiscard]]
static Mic_Result_t begin(Mic_t *mic, const MIC_OP operation) {
    auto const watched = dma_ring_init(&mic->ring, mic->pair->stream, mic->items);

    if (watched.status != DMA_RING_OK) {
        return RESULT_FAILED(operation, MIC_ERR_RING, watched.code);
    }

    atomic_store(&mic->restart_needed, false);

    auto const started = adc_dma_start(mic->pair, mic->buffer, mic->items);

    if (started.status != ADC_DMA_OK) {
        return RESULT_FAILED(operation, MIC_ERR_ADC_DMA, started.status);
    }

    timer_trigger_start(mic->timer);
    mic->running = true;

    return RESULT_OK(operation);
}

Mic_Result_t mic_start(Mic_t *mic) {

    if (mic == nullptr) {
        return RESULT_FAILED(MIC_OP_START, MIC_ERR_NULL, 0u);
    }

    if (mic->running) {
        return RESULT_FAILED(MIC_OP_START, MIC_ERR_RUNNING, 0u);
    }

    return begin(mic, MIC_OP_START);
}

// The timer first, then the scan; the mic is stopped only when the stream is
[[nodiscard]]
static Mic_Result_t halt(Mic_t *mic, const MIC_OP operation) {
    timer_trigger_stop(mic->timer);

    auto const stopped = adc_dma_stop(mic->pair);

    if (stopped.status != ADC_DMA_OK) {
        return RESULT_FAILED(operation, MIC_ERR_ADC_DMA, stopped.status);
    }

    mic->running = false;

    return RESULT_OK(operation);
}

Mic_Result_t mic_stop(Mic_t *mic) {

    if (mic == nullptr) {
        return RESULT_FAILED(MIC_OP_STOP, MIC_ERR_NULL, 0u);
    }

    if (!mic->running) {
        return RESULT_OK(MIC_OP_STOP);
    }

    return halt(mic, MIC_OP_STOP);
}

void mic_irq(Mic_t *mic) {

    if (mic == nullptr) {
        return;
    }

    const uint32_t flags = dma_ring_irq(&mic->ring);

    if ((flags & DMA_FLAG_TRANSFER_ERROR) != 0u) {
        mic->dma_errors++;
        atomic_store(&mic->restart_needed, true);
    }
}

Mic_Result_t mic_service(Mic_t *mic) {

    if (mic == nullptr) {
        return RESULT_FAILED(MIC_OP_SERVICE, MIC_ERR_NULL, 0u);
    }

    if (!mic->running) {
        return RESULT_OK(MIC_OP_SERVICE);
    }

    const bool overrun = adc_dma_overrun_seen(mic->pair);
    const bool stream_error = atomic_exchange(&mic->restart_needed, false);

    if (!overrun && !stream_error) {
        return RESULT_OK(MIC_OP_SERVICE);
    }

    // what was lost to laps, and what was waiting and goes now with the restart
    const uint32_t unread = dma_ring_available(&mic->ring);
    const uint32_t lost_before = mic->dropped_before + dma_ring_dropped(&mic->ring) + unread;

    auto const halted = halt(mic, MIC_OP_SERVICE);

    if (halted.status != MIC_OK) {
        atomic_store(&mic->restart_needed, true);           // not done: try again at the next call
        return halted;
    }

    mic->dropped_before = lost_before;
    mic->overruns += overrun ? 1u : 0u;
    mic->recoveries++;

    return begin(mic, MIC_OP_SERVICE);
}

uint32_t mic_available(Mic_t *mic) {
    return mic == nullptr ? 0u : dma_ring_available(&mic->ring);
}

size_t mic_read(Mic_t *mic, uint16_t *out, const size_t max) {

    if (mic == nullptr || out == nullptr) {
        return 0u;
    }

    size_t n = 0u;

    // up to two runs: the one that ends at the end of the buffer, and the one after the wrap
    while (n < max) {
        uint32_t start;
        const uint32_t run = dma_ring_peek(&mic->ring, &start);

        if (run == 0u) {
            break;
        }

        const uint32_t take = run < max - n ? run : (uint32_t)(max - n);

        for (uint32_t i = 0u; i < take; i++) {
            out[n + i] = mic->buffer[start + i];
        }

        if (!dma_ring_consume(&mic->ring, take)) {
            break;
        }

        n += take;
    }

    return n;
}

void mic_stats(const Mic_t *mic, Mic_Stats_t *out) {

    if (mic == nullptr || out == nullptr) {
        return;
    }

    *out = (Mic_Stats_t){
        .dropped = mic->dropped_before + dma_ring_dropped(&mic->ring),
        .dma_errors = mic->dma_errors,
        .overruns = mic->overruns,
        .recoveries = mic->recoveries,
    };
}
