//
// The steps of taking a DMA stream, the same for both controllers: see board_dma1.h.
//

#include "board_dma_internal.h"
#include "board_internal.h"

Board_Result_t board_dma_stream_init(
    const Board_Dma_Controller *controller, Dma_t *out, const uint8_t stream, const Dma_Config *config
) {

    if (out == nullptr || config == nullptr || stream >= BOARD_DMA_STREAM_COUNT) {
        return RESULT_FAILED(BOARD_ERR_DMA, 0u);
    }

    const uint8_t bit = (uint8_t)(1u << stream);

    if ((atomic_fetch_or(controller->taken, bit) & bit) != 0u) {
        return RESULT_FAILED(BOARD_ERR_TAKEN, controller->first_id + stream);
    }

    controller->enable_clock(RCC);

    auto const dma_result = dma_init(out, controller->controller, controller->streams[stream], stream, config);

    if (dma_result.status != DMA_OK) {
        atomic_fetch_and(controller->taken, (uint8_t)~bit);
        return RESULT_FAILED(BOARD_ERR_DMA, dma_result.status);
    }

    if (config->irq != 0u) {
        NVIC_EnableIRQ(controller->irqs[stream]);
    }

    return RESULT_OK();
}

void board_dma_stream_release(const Board_Dma_Controller *controller, const uint8_t stream) {

    if (stream >= BOARD_DMA_STREAM_COUNT) {
        return;
    }

    atomic_fetch_and(controller->taken, (uint8_t)~(1u << stream));
}
