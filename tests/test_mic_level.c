//
// Tests for mic_level: what a block of samples says about the signal.
//
// Pure arithmetic, no fakes. Every expected value is worked out by hand:
//   mean = sum / count, rounded down; deviation = sample - mean;
//   rms = floor(sqrt(floor(sum of deviation^2 / count))); peak = the largest |deviation|;
//   clipped = samples equal to 0 or at or above full scale.

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "mic_level.h"

#define FULL_SCALE_12_BIT 4095u

static Mic_Level_t level;

void setUp(void) {
    memset(&level, 0xA5, sizeof level);
}

void tearDown(void) {}

static void expect_level(const uint16_t min, const uint16_t max, const uint16_t mean,
                         const uint16_t rms, const uint16_t peak, const uint32_t clipped) {
    TEST_ASSERT_EQUAL_UINT16(min, level.min);
    TEST_ASSERT_EQUAL_UINT16(max, level.max);
    TEST_ASSERT_EQUAL_UINT16(mean, level.mean);
    TEST_ASSERT_EQUAL_UINT16(rms, level.rms);
    TEST_ASSERT_EQUAL_UINT16(peak, level.peak);
    TEST_ASSERT_EQUAL_UINT32(clipped, level.clipped);
}

void test_a_constant_signal_has_its_value_as_the_offset_and_no_sound(void) {
    const uint16_t samples[] = {2000u, 2000u, 2000u, 2000u};

    TEST_ASSERT_TRUE(mic_level_measure(samples, 4u, FULL_SCALE_12_BIT, &level));

    expect_level(2000u, 2000u, 2000u, 0u, 0u, 0u);
}

void test_a_square_wave_around_2000_has_that_rms_and_peak(void) {
    const uint16_t samples[] = {1900u, 2100u, 1900u, 2100u};            // mean 2000, deviation +-100

    TEST_ASSERT_TRUE(mic_level_measure(samples, 4u, FULL_SCALE_12_BIT, &level));

    expect_level(1900u, 2100u, 2000u, 100u, 100u, 0u);
}

void test_rms_and_peak_are_measured_from_the_offset_not_from_zero(void) {
    const uint16_t samples[] = {1000u, 3000u};                          // mean 2000, deviation +-1000

    TEST_ASSERT_TRUE(mic_level_measure(samples, 2u, FULL_SCALE_12_BIT, &level));

    expect_level(1000u, 3000u, 2000u, 1000u, 1000u, 0u);
}

void test_an_uneven_signal_has_a_rms_that_is_not_its_peak(void) {
    const uint16_t samples[] = {2000u, 2000u, 2000u, 2400u};
    // sum 8400, mean 2100; deviations -100 -100 -100 +300; squares 3 * 10000 + 90000 = 120000;
    // 120000 / 4 = 30000; sqrt 173.2 -> 173; peak 300

    TEST_ASSERT_TRUE(mic_level_measure(samples, 4u, FULL_SCALE_12_BIT, &level));

    expect_level(2000u, 2400u, 2100u, 173u, 300u, 0u);
}

void test_the_mean_is_rounded_down(void) {
    const uint16_t samples[] = {10u, 11u};              // sum 21, mean 10; deviations 0 and 1; 1 / 2 -> 0

    TEST_ASSERT_TRUE(mic_level_measure(samples, 2u, FULL_SCALE_12_BIT, &level));

    expect_level(10u, 11u, 10u, 0u, 1u, 0u);
}

void test_the_rms_is_rounded_down(void) {
    const uint16_t samples[] = {1999u, 2002u};
    // sum 4001, mean 2000; deviations -1 and +2; squares 1 + 4 = 5; 5 / 2 -> 2; sqrt 1.41 -> 1

    TEST_ASSERT_TRUE(mic_level_measure(samples, 2u, FULL_SCALE_12_BIT, &level));

    expect_level(1999u, 2002u, 2000u, 1u, 2u, 0u);
}

void test_the_rms_of_an_exact_square_is_exact(void) {
    const uint16_t samples[] = {1745u, 2255u};          // mean 2000, deviation +-255, 255 * 255 = 65025

    TEST_ASSERT_TRUE(mic_level_measure(samples, 2u, FULL_SCALE_12_BIT, &level));

    TEST_ASSERT_EQUAL_UINT16(255u, level.rms);
}

void test_a_swing_over_the_whole_range_is_clipped_at_both_ends(void) {
    const uint16_t samples[] = {0u, 4095u};
    // sum 4095, mean 2047; deviations -2047 and +2048; squares 4190209 + 4194304 = 8384513;
    // 8384513 / 2 = 4192256; sqrt 2047.5 -> 2047; peak 2048

    TEST_ASSERT_TRUE(mic_level_measure(samples, 2u, FULL_SCALE_12_BIT, &level));

    expect_level(0u, 4095u, 2047u, 2047u, 2048u, 2u);
}

void test_clipping_counts_zero_full_scale_and_anything_above(void) {
    const uint16_t samples[] = {0u, 1u, 4094u, 4095u, 4100u};

    TEST_ASSERT_TRUE(mic_level_measure(samples, 5u, FULL_SCALE_12_BIT, &level));

    TEST_ASSERT_EQUAL_UINT32(3u, level.clipped);                // 0, 4095 and 4100
}

void test_clipping_follows_the_full_scale_it_is_given(void) {
    const uint16_t samples[] = {1022u, 1023u, 500u};

    TEST_ASSERT_TRUE(mic_level_measure(samples, 3u, 1023u, &level));            // a 10-bit ADC

    TEST_ASSERT_EQUAL_UINT32(1u, level.clipped);
}

void test_the_min_and_the_max_are_found_wherever_they_are(void) {
    const uint16_t samples[] = {2000u, 3000u, 1000u, 2500u, 1500u};

    TEST_ASSERT_TRUE(mic_level_measure(samples, 5u, FULL_SCALE_12_BIT, &level));

    TEST_ASSERT_EQUAL_UINT16(1000u, level.min);
    TEST_ASSERT_EQUAL_UINT16(3000u, level.max);
}

void test_a_single_sample_is_its_own_offset(void) {
    const uint16_t samples[] = {1551u};

    TEST_ASSERT_TRUE(mic_level_measure(samples, 1u, FULL_SCALE_12_BIT, &level));

    expect_level(1551u, 1551u, 1551u, 0u, 0u, 0u);
}

void test_only_the_first_count_samples_are_measured(void) {
    const uint16_t samples[] = {2000u, 2000u, 4095u, 0u};

    TEST_ASSERT_TRUE(mic_level_measure(samples, 2u, FULL_SCALE_12_BIT, &level));

    expect_level(2000u, 2000u, 2000u, 0u, 0u, 0u);
}

void test_the_longest_block_of_full_scale_samples_does_not_overflow(void) {
    static uint16_t samples[MIC_LEVEL_MAX_SAMPLES];

    for (uint32_t i = 0u; i < MIC_LEVEL_MAX_SAMPLES; i++) {
        samples[i] = 4095u;
    }

    TEST_ASSERT_TRUE(mic_level_measure(samples, MIC_LEVEL_MAX_SAMPLES, FULL_SCALE_12_BIT, &level));

    expect_level(4095u, 4095u, 4095u, 0u, 0u, MIC_LEVEL_MAX_SAMPLES);
}

void test_the_longest_block_of_the_largest_samples_the_sum_can_hold_still_adds_up(void) {
    static uint16_t samples[MIC_LEVEL_MAX_SAMPLES];

    for (uint32_t i = 0u; i < MIC_LEVEL_MAX_SAMPLES; i++) {
        samples[i] = 65535u;                            // 65535 * 65535 = 4294836225, under 2^32
    }

    TEST_ASSERT_TRUE(mic_level_measure(samples, MIC_LEVEL_MAX_SAMPLES, 65535u, &level));

    expect_level(65535u, 65535u, 65535u, 0u, 0u, MIC_LEVEL_MAX_SAMPLES);
}

void test_the_longest_block_with_the_biggest_swing_does_not_overflow(void) {
    static uint16_t samples[MIC_LEVEL_MAX_SAMPLES];

    for (uint32_t i = 0u; i < MIC_LEVEL_MAX_SAMPLES; i++) {
        samples[i] = (i & 1u) != 0u ? 4095u : 0u;       // 32768 zeros and 32767 full scale
    }

    TEST_ASSERT_TRUE(mic_level_measure(samples, MIC_LEVEL_MAX_SAMPLES, FULL_SCALE_12_BIT, &level));

    // sum 32767 * 4095 = 134180865, mean 2047; the rms is about 2047.5
    TEST_ASSERT_EQUAL_UINT16(2047u, level.mean);
    TEST_ASSERT_UINT16_WITHIN(1u, 2047u, level.rms);
    TEST_ASSERT_EQUAL_UINT16(2048u, level.peak);
    TEST_ASSERT_EQUAL_UINT32(MIC_LEVEL_MAX_SAMPLES, level.clipped);
}

void test_a_block_that_cannot_be_measured_is_refused_and_leaves_the_output_alone(void) {
    static uint16_t samples[MIC_LEVEL_MAX_SAMPLES + 1u];
    Mic_Level_t before;
    memcpy(&before, &level, sizeof level);

    TEST_ASSERT_FALSE(mic_level_measure(nullptr, 4u, FULL_SCALE_12_BIT, &level));
    TEST_ASSERT_FALSE(mic_level_measure(samples, 4u, FULL_SCALE_12_BIT, nullptr));
    TEST_ASSERT_FALSE(mic_level_measure(samples, 0u, FULL_SCALE_12_BIT, &level));
    TEST_ASSERT_FALSE(mic_level_measure(samples, MIC_LEVEL_MAX_SAMPLES + 1u, FULL_SCALE_12_BIT, &level));
    TEST_ASSERT_FALSE(mic_level_measure(samples, 4u, 0u, &level));

    TEST_ASSERT_EQUAL_MEMORY(&before, &level, sizeof level);
}

int main(void) {
    UNITY_BEGIN();

    RUN_TEST(test_a_constant_signal_has_its_value_as_the_offset_and_no_sound);
    RUN_TEST(test_a_square_wave_around_2000_has_that_rms_and_peak);
    RUN_TEST(test_rms_and_peak_are_measured_from_the_offset_not_from_zero);
    RUN_TEST(test_an_uneven_signal_has_a_rms_that_is_not_its_peak);
    RUN_TEST(test_the_mean_is_rounded_down);
    RUN_TEST(test_the_rms_is_rounded_down);
    RUN_TEST(test_the_rms_of_an_exact_square_is_exact);
    RUN_TEST(test_a_swing_over_the_whole_range_is_clipped_at_both_ends);
    RUN_TEST(test_clipping_counts_zero_full_scale_and_anything_above);
    RUN_TEST(test_clipping_follows_the_full_scale_it_is_given);
    RUN_TEST(test_the_min_and_the_max_are_found_wherever_they_are);
    RUN_TEST(test_a_single_sample_is_its_own_offset);
    RUN_TEST(test_only_the_first_count_samples_are_measured);
    RUN_TEST(test_the_longest_block_of_full_scale_samples_does_not_overflow);
    RUN_TEST(test_the_longest_block_of_the_largest_samples_the_sum_can_hold_still_adds_up);
    RUN_TEST(test_the_longest_block_with_the_biggest_swing_does_not_overflow);
    RUN_TEST(test_a_block_that_cannot_be_measured_is_refused_and_leaves_the_output_alone);

    return UNITY_END();
}
