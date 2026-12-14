//
// Created by ateco on 15/12/2026.
//

#include "mic_level.h"

// The integer square root, rounded down: the largest r with r * r <= value. One bit at a time from the top.
[[nodiscard]]
static uint32_t integer_sqrt(uint64_t value) {
    uint64_t result = 0u;
    uint64_t bit = 1ull << 62;

    while (bit > value) {
        bit >>= 2;
    }

    while (bit != 0u) {
        if (value >= result + bit) {
            value -= result + bit;
            result = (result >> 1) + bit;
        } else {
            result >>= 1;
        }

        bit >>= 2;
    }

    return (uint32_t)result;
}

bool mic_level_measure(const uint16_t *samples, const uint32_t count, const uint16_t full_scale, Mic_Level_t *out) {

    if (samples == nullptr || out == nullptr || count == 0u || count > MIC_LEVEL_MAX_SAMPLES || full_scale == 0u) {
        return false;
    }

    uint16_t min = samples[0];
    uint16_t max = samples[0];
    uint32_t sum = 0u;                  // at most 65535 samples of at most 65535: 4294836225, which fits
    uint32_t clipped = 0u;

    for (uint32_t i = 0u; i < count; i++) {
        const uint16_t sample = samples[i];

        min = sample < min ? sample : min;
        max = sample > max ? sample : max;
        sum += sample;
        clipped += (sample == 0u || sample >= full_scale) ? 1u : 0u;
    }

    const uint16_t mean = (uint16_t)(sum / count);
    uint64_t squares = 0u;
    uint32_t peak = 0u;

    for (uint32_t i = 0u; i < count; i++) {
        const int32_t deviation = (int32_t)samples[i] - (int32_t)mean;
        const uint32_t size = (uint32_t)(deviation < 0 ? -deviation : deviation);

        peak = size > peak ? size : peak;
        squares += (uint64_t)size * size;
    }

    *out = (Mic_Level_t){
        .min = min,
        .max = max,
        .mean = mean,
        .rms = (uint16_t)integer_sqrt(squares / count),
        .peak = (uint16_t)peak,
        .clipped = clipped,
    };

    return true;
}
