//
// Created by ateco on 13/12/2026.
//

#include "dma.h"

#include "common.h"

#define RESULT_OK(op) ((Dma_Result_t){ .operation = (op) })
#define RESULT_FAILED(op, failed_status, detail) ((Dma_Result_t){ \
    .status = (failed_status), .operation = (op), .code = (uint32_t)(detail), .line = __LINE__ \
})

constexpr uint8_t STREAM_COUNT = 8u;
constexpr uint8_t CHANNEL_COUNT = 8u;
constexpr uint8_t STREAMS_PER_STATUS_REGISTER = 4u;

constexpr uint32_t IRQ_MASK = DMA_IRQ_DIRECT_MODE_ERROR | DMA_IRQ_TRANSFER_ERROR
    | DMA_IRQ_HALF_TRANSFER | DMA_IRQ_TRANSFER_COMPLETE;

constexpr uint32_t FLAG_MASK = DMA_FLAG_FIFO_ERROR | DMA_FLAG_DIRECT_MODE_ERROR
    | DMA_FLAG_TRANSFER_ERROR | DMA_FLAG_HALF_TRANSFER | DMA_FLAG_TRANSFER_COMPLETE;

// Where the flags of a stream start inside LISR/HISR and LIFCR/HIFCR: the streams of one
// register (0..3 in the low one, 4..7 in the high one) are spaced unevenly.
static constexpr uint8_t flag_shift[STREAMS_PER_STATUS_REGISTER] = {0u, 6u, 16u, 22u};

[[nodiscard]]
static bool config_is_valid(const uint8_t index, const Dma_Config *config) {
    return index < STREAM_COUNT
        && config->channel < CHANNEL_COUNT
        && config->direction <= DMA_DIR_MEMORY_TO_PERIPHERAL
        && config->priority <= DMA_PRIORITY_VERY_HIGH
        && config->data_size <= DMA_SIZE_32BIT
        && (config->irq & ~IRQ_MASK) == 0u;
}

// Memory steps up, the peripheral does not, the DMA is the flow controller (the count is ours)
// and the FIFO stays in direct mode: those bits are 0 in a fresh CR. The item is the same width
// on both sides.
[[nodiscard]]
static uint32_t control_bits(const Dma_Config *config) {
    uint32_t cr = (uint32_t)config->channel << DMA_SxCR_CHSEL_Pos;

    cr |= (uint32_t)config->priority << DMA_SxCR_PL_Pos;
    cr |= (uint32_t)config->direction << DMA_SxCR_DIR_Pos;
    cr |= (uint32_t)config->data_size << DMA_SxCR_PSIZE_Pos;
    cr |= (uint32_t)config->data_size << DMA_SxCR_MSIZE_Pos;
    cr |= DMA_SxCR_MINC;
    cr |= config->circular ? DMA_SxCR_CIRC : 0u;
    cr |= config->irq;

    return cr;
}

Dma_Result_t dma_init(
    Dma_t *out,
    DMA_TypeDef *controller,
    DMA_Stream_TypeDef *stream,
    const uint8_t index,
    const Dma_Config *config
) {

    if (out == nullptr || controller == nullptr || stream == nullptr || config == nullptr) {
        return RESULT_FAILED(DMA_OP_INIT, DMA_ERR_NULL, 0u);
    }

    if (!config_is_valid(index, config)) {
        return RESULT_FAILED(DMA_OP_INIT, DMA_ERR_CONFIG, 0u);
    }

    if ((stream->CR & DMA_SxCR_EN) != 0u) {
        return RESULT_FAILED(DMA_OP_INIT, DMA_ERR_BUSY, stream->CR);
    }

    // a whole write, so nothing the stream was left with survives
    stream->CR = control_bits(config);

    out->controller = controller;
    out->stream = stream;
    out->index = index;
    out->config = *config;

    return RESULT_OK(DMA_OP_INIT);
}

Dma_Result_t dma_start(Dma_t *dma, const uintptr_t peripheral, void *memory, const uint16_t count) {

    if (dma == nullptr || dma->stream == nullptr || peripheral == 0u || memory == nullptr) {
        return RESULT_FAILED(DMA_OP_START, DMA_ERR_NULL, 0u);
    }

    if (count == 0u) {
        return RESULT_FAILED(DMA_OP_START, DMA_ERR_COUNT, 0u);
    }

    const uintptr_t item_mask = (1u << dma->config.data_size) - 1u;

    if ((peripheral & item_mask) != 0u) {
        return RESULT_FAILED(DMA_OP_START, DMA_ERR_ALIGN, peripheral);
    }

    if (((uintptr_t)memory & item_mask) != 0u) {
        return RESULT_FAILED(DMA_OP_START, DMA_ERR_ALIGN, (uintptr_t)memory);
    }

    if ((dma->stream->CR & DMA_SxCR_EN) != 0u) {
        return RESULT_FAILED(DMA_OP_START, DMA_ERR_BUSY, dma->stream->CR);
    }

    // a flag left from the last transfer would raise the interrupt the moment EN is set
    dma_flags_clear(dma, FLAG_MASK);

    dma->stream->PAR = (uint32_t)peripheral;
    dma->stream->M0AR = (uint32_t)(uintptr_t)memory;
    dma->stream->NDTR = count;
    dma->stream->CR |= DMA_SxCR_EN;

    return RESULT_OK(DMA_OP_START);
}

Dma_Result_t dma_stop(Dma_t *dma) {

    if (dma == nullptr || dma->stream == nullptr) {
        return RESULT_FAILED(DMA_OP_STOP, DMA_ERR_NULL, 0u);
    }

    if ((dma->stream->CR & DMA_SxCR_EN) == 0u) {
        return RESULT_OK(DMA_OP_STOP);
    }

    dma->stream->CR &= ~(uint32_t)DMA_SxCR_EN;

    // EN reads 1 until the stream has finished the transfer it is in
    if (!common_wait_for(&dma->stream->CR, DMA_SxCR_EN, 0u, COMMON_WAIT_DEFAULT)) {
        return RESULT_FAILED(DMA_OP_STOP, DMA_ERR_TIMEOUT, dma->stream->CR);
    }

    return RESULT_OK(DMA_OP_STOP);
}

bool dma_is_running(const Dma_t *dma) {
    return dma != nullptr && dma->stream != nullptr && (dma->stream->CR & DMA_SxCR_EN) != 0u;
}

uint16_t dma_remaining(const Dma_t *dma) {

    if (dma == nullptr || dma->stream == nullptr) {
        return 0u;
    }

    return (uint16_t)dma->stream->NDTR;
}

uint32_t dma_flags(const Dma_t *dma) {

    if (dma == nullptr || dma->controller == nullptr) {
        return 0u;
    }

    const uint32_t status = dma->index < STREAMS_PER_STATUS_REGISTER
        ? dma->controller->LISR
        : dma->controller->HISR;

    return (status >> flag_shift[dma->index % STREAMS_PER_STATUS_REGISTER]) & FLAG_MASK;
}

void dma_flags_clear(Dma_t *dma, const uint32_t flags) {

    if (dma == nullptr || dma->controller == nullptr) {
        return;
    }

    const uint32_t bits = (flags & FLAG_MASK) << flag_shift[dma->index % STREAMS_PER_STATUS_REGISTER];

    if (bits == 0u) {
        return;
    }

    // the clear registers act on the bits written as 1, a plain write leaves the others alone
    if (dma->index < STREAMS_PER_STATUS_REGISTER) {
        dma->controller->LIFCR = bits;
    } else {
        dma->controller->HIFCR = bits;
    }
}
