//
// Created by ateco on 14/12/2026.
//

#include "adc_dma.h"

#define RESULT_OK(op) ((Adc_Dma_Result_t){ .operation = (op) })
#define RESULT_FAILED(op, failed_status, detail) ((Adc_Dma_Result_t){ \
    .status = (failed_status), .operation = (op), .code = (uint32_t)(detail), .line = __LINE__ \
})

[[nodiscard]]
static uint32_t stream_problems(const Dma_Config *config) {
    uint32_t bad = 0u;

    bad |= config->direction == DMA_DIR_PERIPHERAL_TO_MEMORY ? 0u : ADC_DMA_BAD_DIRECTION;
    bad |= config->circular ? 0u : ADC_DMA_BAD_NOT_CIRCULAR;
    bad |= config->data_size == DMA_SIZE_16BIT ? 0u : ADC_DMA_BAD_ITEM_SIZE;

    return bad;
}

Adc_Dma_Result_t adc_dma_init(Adc_Dma_t *out, Adc_t *adc, Dma_t *stream) {

    if (out == nullptr || adc == nullptr || stream == nullptr) {
        return RESULT_FAILED(ADC_DMA_OP_INIT, ADC_DMA_ERR_NULL, 0u);
    }

    const uint32_t bad = stream_problems(&stream->config);

    if (bad != 0u) {
        return RESULT_FAILED(ADC_DMA_OP_INIT, ADC_DMA_ERR_CONFIG, bad);
    }

    *out = (Adc_Dma_t){ .adc = adc, .stream = stream, .buffer = nullptr, .items = 0u };

    return RESULT_OK(ADC_DMA_OP_INIT);
}

Adc_Dma_Result_t adc_dma_start(Adc_Dma_t *dma, uint16_t *buffer, const uint16_t items) {

    if (dma == nullptr || dma->adc == nullptr || buffer == nullptr) {
        return RESULT_FAILED(ADC_DMA_OP_START, ADC_DMA_ERR_NULL, 0u);
    }

    const uint8_t frame = dma->adc->sequence_length;

    if (frame == 0u) {
        return RESULT_FAILED(ADC_DMA_OP_START, ADC_DMA_ERR_SEQUENCE, 0u);
    }

    if (items == 0u || items % frame != 0u) {
        return RESULT_FAILED(ADC_DMA_OP_START, ADC_DMA_ERR_SEQUENCE, items);
    }

    if (dma_is_running(dma->stream)) {
        return RESULT_FAILED(ADC_DMA_OP_START, ADC_DMA_ERR_BUSY, 0u);
    }

    // a flag left from before (an overrun, an end of conversion) must not pass for the first sample
    adc_flags_clear(dma->adc, ADC_FLAG_EOC | ADC_FLAG_OVERRUN);

    auto const started = dma_start(dma->stream, adc_data_address(dma->adc), buffer, items);

    if (started.status != DMA_OK) {
        return RESULT_FAILED(ADC_DMA_OP_START, ADC_DMA_ERR_DMA, started.status);
    }

    adc_dma_request(dma->adc, true);
    adc_trigger_arm(dma->adc);

    dma->buffer = buffer;
    dma->items = items;

    return RESULT_OK(ADC_DMA_OP_START);
}

Adc_Dma_Result_t adc_dma_stop(Adc_Dma_t *dma) {

    if (dma == nullptr || dma->adc == nullptr) {
        return RESULT_FAILED(ADC_DMA_OP_STOP, ADC_DMA_ERR_NULL, 0u);
    }

    adc_trigger_disarm(dma->adc);

    auto const stopped = dma_stop(dma->stream);

    if (stopped.status != DMA_OK) {
        return RESULT_FAILED(ADC_DMA_OP_STOP, ADC_DMA_ERR_DMA, stopped.status);
    }

    adc_dma_request(dma->adc, false);

    return RESULT_OK(ADC_DMA_OP_STOP);
}

bool adc_dma_overrun_seen(const Adc_Dma_t *dma) {
    return dma != nullptr && dma->adc != nullptr && (adc_flags(dma->adc) & ADC_FLAG_OVERRUN) != 0u;
}

Adc_Dma_Result_t adc_dma_recover(Adc_Dma_t *dma) {

    if (dma == nullptr || dma->adc == nullptr) {
        return RESULT_FAILED(ADC_DMA_OP_RECOVER, ADC_DMA_ERR_NULL, 0u);
    }

    if (dma->buffer == nullptr) {
        return RESULT_FAILED(ADC_DMA_OP_RECOVER, ADC_DMA_ERR_NOT_STARTED, 0u);
    }

    auto const stopped = adc_dma_stop(dma);

    if (stopped.status != ADC_DMA_OK) {
        return RESULT_FAILED(ADC_DMA_OP_RECOVER, stopped.status, stopped.code);
    }

    // start clears the overrun flag before it turns the requests back on
    auto const started = adc_dma_start(dma, dma->buffer, dma->items);

    if (started.status != ADC_DMA_OK) {
        return RESULT_FAILED(ADC_DMA_OP_RECOVER, started.status, started.code);
    }

    return RESULT_OK(ADC_DMA_OP_RECOVER);
}
