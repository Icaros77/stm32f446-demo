//
// Created by ateco on 15/12/2026.
//

#ifndef BLINK_MIC_LEVEL_H
#define BLINK_MIC_LEVEL_H

#include <stdbool.h>
#include <stdint.h>

// What a block of samples says about the signal: where it sits, how loud it is, whether it was cut
// off. Pure arithmetic on a block the caller has: no ADC, no stream, so it is tested on its own.
//
// A microphone with a bias (the MAX9814's output rests at about 1.25 V, not at 0) gives samples that
// swing around a middle that is not zero. `mean` is that middle, the DC offset: the samples minus it
// are the sound. `rms` and `peak` are measured on those, so a silent room reads about 0 and not 1551.

typedef struct {
    uint16_t min;
    uint16_t max;
    uint16_t mean;          // the DC offset, rounded down
    uint16_t rms;           // the root of the mean of the squares of (sample - mean), rounded down
    uint16_t peak;          // the largest |sample - mean|
    uint32_t clipped;       // samples at 0 or at full scale or above: the signal did not fit
} Mic_Level_t;

// The longest block that is measured: a longer one is refused (false). The sums are 64-bit and would
// hold more, but a block that long is not a level any more.
constexpr uint32_t MIC_LEVEL_MAX_SAMPLES = 65535u;

// Measures `count` samples. `full_scale` is the largest value the ADC gives (4095 at 12 bit): a
// sample at it, or above, counts as clipped, and so does one at 0. false, and `out` left alone, for
// a null pointer, no samples, more than MIC_LEVEL_MAX_SAMPLES, or a full scale of 0.
[[nodiscard]]
bool mic_level_measure(const uint16_t *samples, uint32_t count, uint16_t full_scale, Mic_Level_t *out);

#endif //BLINK_MIC_LEVEL_H
