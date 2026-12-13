//
// Tests for the I2C clock setup (standard mode up to 100 kHz, fast mode up to 400 kHz):
//   I2C_TIMING_STATUS i2c_calc_timing(uint32_t pclk_hz, const I2C_Config *config,
//                                     I2C_Timing *out)
//
// with, in i2c.h:
//   I2C_Config  { uint32_t scl_hz; }
//   I2C_Timing  { uint32_t freq_mhz, ccr, trise; bool fast_mode, duty; }
//
// Test naming convention:  test_<function>_<situation>_<what must be true>
//
// Rules these tests define (reference manual, I2C_CR2 / I2C_CCR / I2C_TRISE):
//  - freq_mhz = pclk in whole MHz, goes to CR2.FREQ. Valid range 2..50 MHz.
//    A pclk that is not a whole number of MHz is rejected (FREQ cannot hold it).
//  - The mode follows the requested speed:
//        scl_hz <= 100000   standard mode  (fast_mode = false)
//        scl_hz <= 400000   fast mode      (fast_mode = true, needs pclk >= 4 MHz)
//    duty is always false (Tlow : Thigh = 2 : 1); 16:9 is not supported yet.
//  - CCR is rounded UP, so the real SCL is never faster than requested:
//        standard:  scl = pclk / (2 * CCR)    CCR = ceil(pclk / (2 * scl))
//        fast:      scl = pclk / (3 * CCR)    CCR = ceil(pclk / (3 * scl))
//    CCR is 12 bits (max 0xFFF).
//  - TRISE:
//        standard:  freq_mhz + 1                     (1000 ns maximum rise time)
//        fast:      freq_mhz * 300 / 1000 + 1        (300 ns, integer division)
//  - Checks run in this order, the first failure wins:
//        NULL config or out            I2C_TIMING_NULL
//        pclk not a whole MHz          I2C_TIMING_PCLK_NOT_WHOLE_MHZ
//        pclk outside 2..50 MHz        I2C_TIMING_PCLK_RANGE
//        scl_hz == 0                   I2C_TIMING_SCL_ZERO
//        scl_hz > 400000               I2C_TIMING_SCL_TOO_HIGH
//        fast mode and pclk < 4 MHz    I2C_TIMING_FAST_PCLK_TOO_LOW
//        CCR > 0xFFF                   I2C_TIMING_CCR_OVERFLOW
//  - on any failure *out is left untouched

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "unity.h"
#include "i2c.h"

void setUp(void) {}
void tearDown(void) {}

#define SENTINEL ((I2C_Timing){0xAAAAAAAAu, 0xBBBBBBBBu, 0xCCCCCCCCu, true, true})

static void expect_timing(uint32_t pclk, uint32_t scl, uint32_t freq, uint32_t ccr,
                          uint32_t trise, bool fast) {
    I2C_Config cfg = { .scl_hz = scl };
    I2C_Timing t = SENTINEL;
    TEST_ASSERT_EQUAL_INT(I2C_TIMING_OK, i2c_calc_timing(pclk, &cfg, &t));
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(freq,  t.freq_mhz, "freq_mhz");
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(ccr,   t.ccr,      "ccr");
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(trise, t.trise,    "trise");
    TEST_ASSERT_EQUAL_INT_MESSAGE(fast, t.fast_mode,    "fast_mode");
    TEST_ASSERT_FALSE_MESSAGE(t.duty,                   "duty");
}

static void expect_status(uint32_t pclk, uint32_t scl, I2C_TIMING_STATUS want) {
    I2C_Config cfg = { .scl_hz = scl };
    I2C_Timing t = SENTINEL;
    TEST_ASSERT_EQUAL_INT(want, i2c_calc_timing(pclk, &cfg, &t));
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(0xAAAAAAAAu, t.freq_mhz, "out.freq_mhz touched");
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(0xBBBBBBBBu, t.ccr,      "out.ccr touched");
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(0xCCCCCCCCu, t.trise,    "out.trise touched");
    TEST_ASSERT_TRUE_MESSAGE(t.fast_mode, "out.fast_mode touched");
    TEST_ASSERT_TRUE_MESSAGE(t.duty,      "out.duty touched");
}

/* ---------------------------------------------------------------- */
/* standard mode                                                      */
/* ---------------------------------------------------------------- */

void test_timing_our_board_45mhz_100khz(void) {
    // 45e6 / (2 * 100e3) = 225 exactly, TRISE = 46
    expect_timing(45000000u, 100000u, 45u, 225u, 46u, false);
}

void test_timing_standard_mode_other_clocks(void) {
    expect_timing(42000000u, 100000u, 42u, 210u, 43u, false);
    expect_timing(16000000u, 100000u, 16u,  80u, 17u, false);
    expect_timing( 8000000u, 100000u,  8u,  40u,  9u, false);
    expect_timing(50000000u, 100000u, 50u, 250u, 51u, false);
}

void test_timing_standard_mode_slower_bus(void) {
    expect_timing(45000000u, 50000u, 45u, 450u, 46u, false);
}

void test_timing_standard_mode_lowest_clock(void) {
    expect_timing(2000000u, 100000u, 2u, 10u, 3u, false);
}

void test_timing_standard_exact_division_is_not_rounded_up(void) {
    // 45e6 / 200000 = 225.0 exactly
    expect_timing(45000000u, 100000u, 45u, 225u, 46u, false);
}

void test_timing_standard_rounds_up_so_scl_is_not_faster_than_requested(void) {
    // 45e6 / (2 * 99999) = 225.0022 -> 226 (real SCL 99.557 kHz)
    expect_timing(45000000u, 99999u, 45u, 226u, 46u, false);
}

/* ---------------------------------------------------------------- */
/* fast mode                                                          */
/* ---------------------------------------------------------------- */

void test_timing_our_board_45mhz_400khz(void) {
    // 45e6 / (3 * 400e3) = 37.5 -> 38 (real SCL 394.7 kHz); TRISE = 45*300/1000 + 1 = 14
    expect_timing(45000000u, 400000u, 45u, 38u, 14u, true);
}

void test_timing_fast_mode_other_clocks(void) {
    expect_timing(42000000u, 400000u, 42u, 35u, 13u, true);    // 35.0 exactly
    expect_timing(16000000u, 400000u, 16u, 14u,  5u, true);    // 13.33 -> 14, 4.8 -> 4, +1
    expect_timing( 8000000u, 400000u,  8u,  7u,  3u, true);    // 6.67 -> 7, 2.4 -> 2, +1
    expect_timing(50000000u, 400000u, 50u, 42u, 16u, true);    // 41.67 -> 42, 15, +1
}

void test_timing_fast_exact_division_is_not_rounded_up(void) {
    // 36e6 / 1.2e6 = 30.0 exactly
    expect_timing(36000000u, 400000u, 36u, 30u, 11u, true);
}

void test_timing_fast_mode_lowest_allowed_clock(void) {
    // 4e6 / 1.2e6 = 3.33 -> 4; TRISE = 4*300/1000 = 1, +1 = 2
    expect_timing(4000000u, 400000u, 4u, 4u, 2u, true);
}

void test_timing_fast_mode_slower_than_the_maximum(void) {
    // 45e6 / (3 * 200e3) = 75 exactly
    expect_timing(45000000u, 200000u, 45u, 75u, 14u, true);
}

/* ---------------------------------------------------------------- */
/* the boundary between the two modes                                 */
/* ---------------------------------------------------------------- */

void test_timing_100khz_is_still_standard_mode(void) {
    I2C_Config cfg = { .scl_hz = 100000u };
    I2C_Timing t = SENTINEL;
    TEST_ASSERT_EQUAL_INT(I2C_TIMING_OK, i2c_calc_timing(45000000u, &cfg, &t));
    TEST_ASSERT_FALSE(t.fast_mode);
}

void test_timing_100khz_plus_one_hz_is_fast_mode(void) {
    // 45e6 / (3 * 100001) = 149.998 -> 150
    expect_timing(45000000u, 100001u, 45u, 150u, 14u, true);
}

/* ---------------------------------------------------------------- */
/* clock range                                                        */
/* ---------------------------------------------------------------- */

void test_timing_pclk_2mhz_and_50mhz_are_accepted(void) {
    expect_timing( 2000000u, 100000u,  2u,  10u,  3u, false);
    expect_timing(50000000u, 100000u, 50u, 250u, 51u, false);
}

void test_timing_pclk_below_2mhz_is_rejected(void) {
    expect_status(1000000u, 100000u, I2C_TIMING_PCLK_RANGE);
    expect_status(0u,       100000u, I2C_TIMING_PCLK_RANGE);
}

void test_timing_pclk_above_50mhz_is_rejected(void) {
    expect_status(51000000u, 100000u, I2C_TIMING_PCLK_RANGE);
}

void test_timing_pclk_range_applies_to_fast_mode_too(void) {
    expect_status(51000000u, 400000u, I2C_TIMING_PCLK_RANGE);
    expect_status(60000000u, 100001u, I2C_TIMING_PCLK_RANGE);
    expect_status(1000000u,  400000u, I2C_TIMING_PCLK_RANGE);   // not FAST_PCLK_TOO_LOW
    expect_status(0u,        400000u, I2C_TIMING_PCLK_RANGE);
}

void test_timing_pclk_not_a_whole_number_of_mhz_is_rejected(void) {
    expect_status(45000001u, 100000u, I2C_TIMING_PCLK_NOT_WHOLE_MHZ);
    expect_status(44999999u, 100000u, I2C_TIMING_PCLK_NOT_WHOLE_MHZ);
    expect_status(2000001u,  100000u, I2C_TIMING_PCLK_NOT_WHOLE_MHZ);
    expect_status(1999999u,  100000u, I2C_TIMING_PCLK_NOT_WHOLE_MHZ);
}

/* ---------------------------------------------------------------- */
/* scl range                                                          */
/* ---------------------------------------------------------------- */

void test_timing_scl_zero_is_rejected(void) {
    expect_status(45000000u, 0u, I2C_TIMING_SCL_ZERO);
}

void test_timing_scl_400khz_is_accepted_and_one_hz_more_is_rejected(void) {
    expect_timing(45000000u, 400000u, 45u, 38u, 14u, true);
    expect_status(45000000u, 400001u, I2C_TIMING_SCL_TOO_HIGH);
}

void test_timing_scl_far_above_the_limit_is_rejected(void) {
    expect_status(45000000u, 1000000u, I2C_TIMING_SCL_TOO_HIGH);
    expect_status(45000000u, 0xFFFFFFFFu, I2C_TIMING_SCL_TOO_HIGH);
}

void test_timing_fast_mode_needs_at_least_4mhz(void) {
    expect_status(3000000u, 400000u, I2C_TIMING_FAST_PCLK_TOO_LOW);
    expect_status(2000000u, 100001u, I2C_TIMING_FAST_PCLK_TOO_LOW);
    expect_timing(4000000u, 100001u, 4u, 14u, 2u, true);        // 4e6 / 300003 = 13.33 -> 14
}

void test_timing_standard_mode_works_below_4mhz(void) {
    expect_timing(3000000u, 100000u, 3u, 15u, 4u, false);
}

/* ---------------------------------------------------------------- */
/* CCR is 12 bits                                                     */
/* ---------------------------------------------------------------- */

void test_timing_ccr_0xfff_is_accepted(void) {
    // 50e6 / (2 * 6106) = 4094.4 -> 4095 = 0xFFF
    expect_timing(50000000u, 6106u, 50u, 4095u, 51u, false);
}

void test_timing_ccr_0x1000_is_rejected(void) {
    // 50e6 / (2 * 6105) = 4095.004 -> 4096
    expect_status(50000000u, 6105u, I2C_TIMING_CCR_OVERFLOW);
}

void test_timing_very_slow_bus_overflows_ccr(void) {
    expect_status(45000000u, 1u, I2C_TIMING_CCR_OVERFLOW);
}

/* ---------------------------------------------------------------- */
/* the real SCL never exceeds the request, and CCR is the smallest    */
/* ---------------------------------------------------------------- */

void test_timing_rounding_property_over_a_sweep(void) {
    static const uint32_t pclks[] = {2000000u, 8000000u, 16000000u, 42000000u, 45000000u, 50000000u};
    static const uint32_t scls[]  = {20000u, 33333u, 99999u, 100000u, 100001u, 123457u,
                                     250000u, 399999u, 400000u};
    for (size_t i = 0; i < sizeof pclks / sizeof pclks[0]; i++) {
        for (size_t j = 0; j < sizeof scls / sizeof scls[0]; j++) {
            I2C_Config cfg = { .scl_hz = scls[j] };
            I2C_Timing t = SENTINEL;
            I2C_TIMING_STATUS s = i2c_calc_timing(pclks[i], &cfg, &t);
            if (s != I2C_TIMING_OK) {
                continue;       // 2 MHz cannot do fast mode, etc.: covered elsewhere
            }
            uint64_t k = t.fast_mode ? 3u : 2u;
            // real scl <= requested:   pclk / (k * ccr) <= scl
            TEST_ASSERT_TRUE_MESSAGE((uint64_t)pclks[i] <= (uint64_t)scls[j] * k * t.ccr,
                                     "SCL faster than requested");
            // smallest such ccr:       pclk / (k * (ccr - 1)) > scl
            TEST_ASSERT_TRUE_MESSAGE((uint64_t)pclks[i] > (uint64_t)scls[j] * k * (t.ccr - 1u),
                                     "CCR larger than necessary");
        }
    }
}

/* ---------------------------------------------------------------- */
/* nullptr and precedence of the checks                                  */
/* ---------------------------------------------------------------- */

void test_timing_null_config_is_rejected(void) {
    I2C_Timing t = SENTINEL;
    TEST_ASSERT_EQUAL_INT(I2C_TIMING_NULL, i2c_calc_timing(45000000u, nullptr, &t));
    TEST_ASSERT_EQUAL_HEX32(0xAAAAAAAAu, t.freq_mhz);
}

void test_timing_null_out_is_rejected(void) {
    I2C_Config cfg = { .scl_hz = 100000u };
    TEST_ASSERT_EQUAL_INT(I2C_TIMING_NULL, i2c_calc_timing(45000000u, &cfg, nullptr));
}

void test_timing_null_is_checked_before_everything_else(void) {
    I2C_Timing t = SENTINEL;
    TEST_ASSERT_EQUAL_INT(I2C_TIMING_NULL, i2c_calc_timing(1500000u, nullptr, &t));
}

void test_timing_whole_mhz_is_checked_before_the_range(void) {
    // 1.5 MHz is both fractional and out of range: the first rule wins
    expect_status(1500000u, 100000u, I2C_TIMING_PCLK_NOT_WHOLE_MHZ);
}

void test_timing_pclk_range_is_checked_before_scl(void) {
    expect_status(1000000u, 0u,        I2C_TIMING_PCLK_RANGE);
    expect_status(51000000u, 1000000u, I2C_TIMING_PCLK_RANGE);
}

void test_timing_scl_too_high_is_checked_before_fast_mode_pclk(void) {
    expect_status(3000000u, 500000u, I2C_TIMING_SCL_TOO_HIGH);
}

void test_timing_scl_zero_is_checked_before_ccr(void) {
    expect_status(45000000u, 0u, I2C_TIMING_SCL_ZERO);
}

/* ---------------------------------------------------------------- */

int main(void) {
    UNITY_BEGIN();

    RUN_TEST(test_timing_our_board_45mhz_100khz);
    RUN_TEST(test_timing_standard_mode_other_clocks);
    RUN_TEST(test_timing_standard_mode_slower_bus);
    RUN_TEST(test_timing_standard_mode_lowest_clock);
    RUN_TEST(test_timing_standard_exact_division_is_not_rounded_up);
    RUN_TEST(test_timing_standard_rounds_up_so_scl_is_not_faster_than_requested);

    RUN_TEST(test_timing_our_board_45mhz_400khz);
    RUN_TEST(test_timing_fast_mode_other_clocks);
    RUN_TEST(test_timing_fast_exact_division_is_not_rounded_up);
    RUN_TEST(test_timing_fast_mode_lowest_allowed_clock);
    RUN_TEST(test_timing_fast_mode_slower_than_the_maximum);

    RUN_TEST(test_timing_100khz_is_still_standard_mode);
    RUN_TEST(test_timing_100khz_plus_one_hz_is_fast_mode);

    RUN_TEST(test_timing_pclk_2mhz_and_50mhz_are_accepted);
    RUN_TEST(test_timing_pclk_below_2mhz_is_rejected);
    RUN_TEST(test_timing_pclk_above_50mhz_is_rejected);
    RUN_TEST(test_timing_pclk_range_applies_to_fast_mode_too);
    RUN_TEST(test_timing_pclk_not_a_whole_number_of_mhz_is_rejected);

    RUN_TEST(test_timing_scl_zero_is_rejected);
    RUN_TEST(test_timing_scl_400khz_is_accepted_and_one_hz_more_is_rejected);
    RUN_TEST(test_timing_scl_far_above_the_limit_is_rejected);
    RUN_TEST(test_timing_fast_mode_needs_at_least_4mhz);
    RUN_TEST(test_timing_standard_mode_works_below_4mhz);

    RUN_TEST(test_timing_ccr_0xfff_is_accepted);
    RUN_TEST(test_timing_ccr_0x1000_is_rejected);
    RUN_TEST(test_timing_very_slow_bus_overflows_ccr);

    RUN_TEST(test_timing_rounding_property_over_a_sweep);

    RUN_TEST(test_timing_null_config_is_rejected);
    RUN_TEST(test_timing_null_out_is_rejected);
    RUN_TEST(test_timing_null_is_checked_before_everything_else);
    RUN_TEST(test_timing_whole_mhz_is_checked_before_the_range);
    RUN_TEST(test_timing_pclk_range_is_checked_before_scl);
    RUN_TEST(test_timing_scl_too_high_is_checked_before_fast_mode_pclk);
    RUN_TEST(test_timing_scl_zero_is_checked_before_ccr);

    return UNITY_END();
}
