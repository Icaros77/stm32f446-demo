//
// Tests for validating a clock configuration without touching any register:
//   RCC_CONFIG_STATUS rcc_config_verify(const RCC_Config *config, RCC_Clocks *out)
//
// Test naming convention:  test_<function>_<situation>_<what must be true>
//
// Rules these tests define (STM32F446 reference manual / datasheet limits):
//    vco_in  = hse / M            must be 1 .. 2 MHz   (inclusive)
//    vco_out = vco_in * N         must be 100 .. 432 MHz (inclusive)
//    sysclk  = vco_out / P        must be <= 180 MHz
//    hclk    = sysclk / ahb_div
//    apb1    = hclk / apb1_div    must be <= 45 MHz
//    apb2    = hclk / apb2_div    must be <= 90 MHz
//  (divide first, then multiply: 25 MHz * 336 would not fit in 32 bits)
//
//  field limits:  M in 2..63,  N in 50..432,  P in {2,4,6,8}
//  dividers:      AHB in {1,2,4,8,16,64,128,256,512},  APB1/APB2 in {1,2,4,8,16}
//
// The checks run in this order, and the FIRST one that fails is the status returned:
//    NULL pointers, HSE zero, M, N, P, VCO in, VCO out, SYSCLK,
//    AHB divider, APB1 divider, APB2 divider, APB1 limit, APB2 limit
//
// On success: RCC_CONFIG_OK and *out holds the four frequencies.
// On any failure: *out is left untouched.

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "unity.h"

#include "stm32f4xx.h"
#include "rcc.h"

void setUp(void) {}
void tearDown(void) {}

static RCC_Config make(uint32_t hse, uint32_t m, uint32_t n, uint32_t p,
                       uint32_t ahb, uint32_t apb1, uint32_t apb2) {
    return (RCC_Config){
        .hse_hz = hse, .pllm = m, .plln = n, .pllp = p,
        .ahb_div = ahb, .apb1_div = apb1, .apb2_div = apb2,
    };
}

static void expect_ok(RCC_Config cfg, uint32_t sys, uint32_t hclk,
                      uint32_t apb1, uint32_t apb2) {
    RCC_Clocks c = {0};
    TEST_ASSERT_EQUAL_INT(RCC_CONFIG_OK, rcc_config_verify(&cfg, &c));
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(sys,  c.sysclk_hz, "sysclk_hz");
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(hclk, c.hclk_hz,   "hclk_hz");
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(apb1, c.apb1_hz,   "apb1_hz");
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(apb2, c.apb2_hz,   "apb2_hz");
}

static void expect_status(RCC_Config cfg, RCC_CONFIG_STATUS expected) {
    RCC_Clocks c = {0xAAAAAAAAu, 0xBBBBBBBBu, 0xCCCCCCCCu, 0xDDDDDDDDu};
    TEST_ASSERT_EQUAL_INT(expected, rcc_config_verify(&cfg, &c));
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0xAAAAAAAAu, c.sysclk_hz, "sysclk_hz untouched");
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0xBBBBBBBBu, c.hclk_hz,   "hclk_hz untouched");
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0xCCCCCCCCu, c.apb1_hz,   "apb1_hz untouched");
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0xDDDDDDDDu, c.apb2_hz,   "apb2_hz untouched");
}

// a known good base for the "one thing wrong" tests: 8 MHz / 4 * 180 / 2 = 180 MHz
#define BASE 8000000u, 4u, 180u, 2u, 1u, 4u, 2u

/* ---------------------------------------------------------------- */
/* good configurations                                               */
/* ---------------------------------------------------------------- */

void test_verify_our_180mhz_config(void) {
    expect_ok(make(BASE), 180000000u, 180000000u, 45000000u, 90000000u);
}

void test_verify_the_180mhz_macro_is_valid(void) {
    RCC_Config cfg = RCC_CONFIG_180MHZ;
    RCC_Clocks c = {0};
    TEST_ASSERT_EQUAL_INT(RCC_CONFIG_OK, rcc_config_verify(&cfg, &c));
    TEST_ASSERT_EQUAL_UINT32(180000000u, c.sysclk_hz);
    TEST_ASSERT_EQUAL_UINT32(180000000u, c.hclk_hz);
    TEST_ASSERT_EQUAL_UINT32(45000000u,  c.apb1_hz);
    TEST_ASSERT_EQUAL_UINT32(90000000u,  c.apb2_hz);
}

void test_verify_84mhz_config(void) {
    // 8 MHz / 4 = 2 MHz VCO input, * 84 = 168 MHz, / 2 = 84 MHz
    expect_ok(make(8000000u, 4u, 84u, 2u, 1u, 2u, 1u),
              84000000u, 84000000u, 42000000u, 84000000u);
}

void test_verify_divides_before_it_multiplies(void) {
    // 25 MHz crystal: 25e6 / 25 = 1 MHz, * 336 = 336 MHz, / 4 = 84 MHz.
    // Multiplying first would be 8.4e9, which does not fit in 32 bits.
    expect_ok(make(25000000u, 25u, 336u, 4u, 1u, 2u, 1u),
              84000000u, 84000000u, 42000000u, 84000000u);
}

void test_verify_each_valid_p_value(void) {
    // VCO = 360 MHz in every case (8 MHz / 4 * 180)
    expect_ok(make(8000000u, 4u, 180u, 2u, 1u, 4u, 2u), 180000000u, 180000000u, 45000000u, 90000000u);
    expect_ok(make(8000000u, 4u, 180u, 4u, 1u, 2u, 1u),  90000000u,  90000000u, 45000000u, 90000000u);
    expect_ok(make(8000000u, 4u, 180u, 6u, 1u, 2u, 1u),  60000000u,  60000000u, 30000000u, 60000000u);
    expect_ok(make(8000000u, 4u, 180u, 8u, 1u, 1u, 1u),  45000000u,  45000000u, 45000000u, 45000000u);
}

/* ---------------------------------------------------------------- */
/* nullptr pointers and HSE                                             */
/* ---------------------------------------------------------------- */

void test_verify_null_config_is_rejected(void) {
    RCC_Clocks c = {1, 2, 3, 4};
    TEST_ASSERT_EQUAL_INT(RCC_CONFIG_NULL, rcc_config_verify(nullptr, &c));
    TEST_ASSERT_EQUAL_UINT32(1, c.sysclk_hz);
}

void test_verify_null_output_is_rejected(void) {
    RCC_Config cfg = RCC_CONFIG_180MHZ;
    TEST_ASSERT_EQUAL_INT(RCC_CONFIG_NULL, rcc_config_verify(&cfg, nullptr));
}

void test_verify_hse_zero_is_rejected(void) {
    expect_status(make(0u, 4u, 180u, 2u, 1u, 4u, 2u), RCC_CONFIG_HSE_ZERO);
}

/* ---------------------------------------------------------------- */
/* PLLM                                                              */
/* ---------------------------------------------------------------- */

void test_verify_pllm_zero_is_rejected_without_dividing_by_zero(void) {
    expect_status(make(8000000u, 0u, 180u, 2u, 1u, 4u, 2u), RCC_CONFIG_PLLM_RANGE);
}

void test_verify_pllm_one_is_rejected(void) {
    expect_status(make(8000000u, 1u, 180u, 2u, 1u, 4u, 2u), RCC_CONFIG_PLLM_RANGE);
}

void test_verify_pllm_64_is_rejected(void) {
    expect_status(make(8000000u, 64u, 180u, 2u, 1u, 4u, 2u), RCC_CONFIG_PLLM_RANGE);
}

void test_verify_pllm_2_is_accepted(void) {
    // 4 MHz / 2 = 2 MHz, * 100 = 200 MHz, / 2 = 100 MHz
    expect_ok(make(4000000u, 2u, 100u, 2u, 1u, 4u, 2u),
              100000000u, 100000000u, 25000000u, 50000000u);
}

/* ---------------------------------------------------------------- */
/* PLLN                                                              */
/* ---------------------------------------------------------------- */

void test_verify_plln_49_is_rejected_even_though_vco_is_also_low(void) {
    // 2 MHz * 49 = 98 MHz is also below 100, but N is checked first
    expect_status(make(8000000u, 4u, 49u, 2u, 1u, 4u, 2u), RCC_CONFIG_PLLN_RANGE);
}

void test_verify_plln_50_is_accepted(void) {
    // 2 MHz * 50 = 100 MHz exactly, / 2 = 50 MHz ; APB1 /2 = 25 MHz
    expect_ok(make(8000000u, 4u, 50u, 2u, 1u, 2u, 1u),
              50000000u, 50000000u, 25000000u, 50000000u);
}

void test_verify_plln_432_is_accepted(void) {
    // 1 MHz * 432 = 432 MHz exactly, / 4 = 108 MHz
    expect_ok(make(8000000u, 8u, 432u, 4u, 1u, 4u, 2u),
              108000000u, 108000000u, 27000000u, 54000000u);
}

void test_verify_plln_433_is_rejected(void) {
    expect_status(make(8000000u, 8u, 433u, 4u, 1u, 4u, 2u), RCC_CONFIG_PLLN_RANGE);
}

/* ---------------------------------------------------------------- */
/* PLLP                                                              */
/* ---------------------------------------------------------------- */

void test_verify_invalid_p_values_are_rejected(void) {
    static const uint32_t bad[] = { 0u, 1u, 3u, 5u, 7u, 9u, 10u, 16u };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        expect_status(make(8000000u, 4u, 180u, bad[i], 1u, 4u, 2u), RCC_CONFIG_PLLP_INVALID);
    }
}

/* ---------------------------------------------------------------- */
/* VCO input                                                         */
/* ---------------------------------------------------------------- */

void test_verify_vco_input_above_2mhz_is_rejected(void) {
    // 8 MHz / 3 = 2.67 MHz
    expect_status(make(8000000u, 3u, 100u, 2u, 1u, 4u, 2u), RCC_CONFIG_VCO_IN_RANGE);
}

void test_verify_vco_input_exactly_2mhz_is_accepted(void) {
    expect_ok(make(8000000u, 4u, 100u, 2u, 1u, 4u, 2u),
              100000000u, 100000000u, 25000000u, 50000000u);
}

void test_verify_vco_input_exactly_1mhz_is_accepted(void) {
    // 8 MHz / 8 = 1 MHz, * 200 = 200 MHz, / 2 = 100 MHz
    expect_ok(make(8000000u, 8u, 200u, 2u, 1u, 4u, 2u),
              100000000u, 100000000u, 25000000u, 50000000u);
}

void test_verify_vco_input_below_1mhz_is_rejected(void) {
    // 8 MHz / 9 = 0.89 MHz
    expect_status(make(8000000u, 9u, 200u, 2u, 1u, 4u, 2u), RCC_CONFIG_VCO_IN_RANGE);
}

void test_verify_vco_input_one_hz_below_1mhz_is_rejected(void) {
    // 1 999 998 Hz / 2 = 999 999 Hz
    expect_status(make(1999998u, 2u, 100u, 2u, 1u, 4u, 2u), RCC_CONFIG_VCO_IN_RANGE);
}

void test_verify_vco_input_one_hz_above_2mhz_is_rejected(void) {
    // 4 000 002 Hz / 2 = 2 000 001 Hz
    expect_status(make(4000002u, 2u, 100u, 2u, 1u, 4u, 2u), RCC_CONFIG_VCO_IN_RANGE);
}

/* ---------------------------------------------------------------- */
/* VCO output                                                        */
/* ---------------------------------------------------------------- */

void test_verify_vco_output_99mhz_is_rejected(void) {
    // 1 MHz * 99 = 99 MHz
    expect_status(make(8000000u, 8u, 99u, 2u, 1u, 4u, 2u), RCC_CONFIG_VCO_OUT_RANGE);
}

void test_verify_vco_output_one_hz_below_100mhz_is_rejected(void) {
    // 2 020 202 Hz / 2 = 1 010 101 Hz ; * 99 = 99 999 999 Hz
    expect_status(make(2020202u, 2u, 99u, 2u, 1u, 4u, 2u), RCC_CONFIG_VCO_OUT_RANGE);
}

void test_verify_vco_output_100mhz_is_accepted(void) {
    // 1 MHz * 100 = 100 MHz, / 2 = 50 MHz ; APB1 /2 = 25 MHz
    expect_ok(make(8000000u, 8u, 100u, 2u, 1u, 2u, 1u),
              50000000u, 50000000u, 25000000u, 50000000u);
}

void test_verify_vco_output_432mhz_is_accepted(void) {
    // 2 MHz * 216 = 432 MHz, / 4 = 108 MHz
    expect_ok(make(8000000u, 4u, 216u, 4u, 1u, 4u, 2u),
              108000000u, 108000000u, 27000000u, 54000000u);
}

void test_verify_vco_output_434mhz_is_rejected(void) {
    // 2 MHz * 217 = 434 MHz
    expect_status(make(8000000u, 4u, 217u, 4u, 1u, 4u, 2u), RCC_CONFIG_VCO_OUT_RANGE);
}

/* ---------------------------------------------------------------- */
/* SYSCLK                                                            */
/* ---------------------------------------------------------------- */

void test_verify_sysclk_181mhz_is_rejected(void) {
    // 2 MHz * 181 = 362 MHz, / 2 = 181 MHz
    expect_status(make(8000000u, 4u, 181u, 2u, 1u, 4u, 2u), RCC_CONFIG_SYSCLK_TOO_HIGH);
}

void test_verify_sysclk_one_hz_above_180mhz_is_rejected(void) {
    // 3 364 486 Hz / 2 = 1 682 243 Hz ; * 214 = 360 000 002 Hz ; / 2 = 180 000 001 Hz
    expect_status(make(3364486u, 2u, 214u, 2u, 1u, 4u, 2u), RCC_CONFIG_SYSCLK_TOO_HIGH);
}

void test_verify_sysclk_exactly_180mhz_with_a_different_crystal_is_accepted(void) {
    // 4 000 000 Hz / 2 = 2 MHz ; * 180 = 360 MHz ; / 2 = 180 MHz
    expect_ok(make(4000000u, 2u, 180u, 2u, 1u, 4u, 2u), 180000000u, 180000000u, 45000000u, 90000000u);
}

void test_verify_sysclk_216mhz_is_rejected(void) {
    expect_status(make(8000000u, 4u, 216u, 2u, 1u, 4u, 2u), RCC_CONFIG_SYSCLK_TOO_HIGH);
}

/* ---------------------------------------------------------------- */
/* AHB divider                                                       */
/* ---------------------------------------------------------------- */

void test_verify_valid_ahb_dividers_are_accepted(void) {
    static const uint32_t good[] = { 1u, 2u, 4u, 8u, 16u, 64u, 128u, 256u, 512u };
    for (size_t i = 0; i < sizeof good / sizeof good[0]; i++) {
        RCC_Config cfg = make(8000000u, 4u, 180u, 2u, good[i], 4u, 2u);
        RCC_Clocks c = {0};
        TEST_ASSERT_EQUAL_INT_MESSAGE(RCC_CONFIG_OK, rcc_config_verify(&cfg, &c), "divider rejected");
        TEST_ASSERT_EQUAL_UINT32(180000000u, c.sysclk_hz);
        TEST_ASSERT_EQUAL_UINT32(180000000u / good[i], c.hclk_hz);
        TEST_ASSERT_EQUAL_UINT32(180000000u / good[i] / 4u, c.apb1_hz);
        TEST_ASSERT_EQUAL_UINT32(180000000u / good[i] / 2u, c.apb2_hz);
    }
}

void test_verify_invalid_ahb_dividers_are_rejected(void) {
    static const uint32_t bad[] = { 0u, 3u, 5u, 32u, 48u, 1024u };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        expect_status(make(8000000u, 4u, 180u, 2u, bad[i], 4u, 2u), RCC_CONFIG_AHB_DIV_INVALID);
    }
}

/* ---------------------------------------------------------------- */
/* APB dividers and limits                                           */
/* ---------------------------------------------------------------- */

void test_verify_valid_apb_dividers_are_accepted(void) {
    static const uint32_t good[] = { 1u, 2u, 4u, 8u, 16u };
    for (size_t i = 0; i < sizeof good / sizeof good[0]; i++) {
        // 100 MHz sysclk through a /16 AHB (6.25 MHz) so that no APB limit can interfere
        RCC_Config cfg = make(8000000u, 4u, 100u, 2u, 16u, good[i], good[i]);
        RCC_Clocks c = {0};
        TEST_ASSERT_EQUAL_INT_MESSAGE(RCC_CONFIG_OK, rcc_config_verify(&cfg, &c), "divider rejected");
        TEST_ASSERT_EQUAL_UINT32(100000000u / 16u / good[i], c.apb1_hz);
        TEST_ASSERT_EQUAL_UINT32(100000000u / 16u / good[i], c.apb2_hz);
    }
}

void test_verify_invalid_apb1_dividers_are_rejected(void) {
    static const uint32_t bad[] = { 0u, 3u, 5u, 32u };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        expect_status(make(8000000u, 4u, 180u, 2u, 1u, bad[i], 2u), RCC_CONFIG_APB1_DIV_INVALID);
    }
}

void test_verify_invalid_apb2_dividers_are_rejected(void) {
    static const uint32_t bad[] = { 0u, 3u, 6u, 32u };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        expect_status(make(8000000u, 4u, 180u, 2u, 1u, 4u, bad[i]), RCC_CONFIG_APB2_DIV_INVALID);
    }
}

void test_verify_apb1_exactly_45mhz_is_accepted(void) {
    // 180 MHz / 4
    expect_ok(make(8000000u, 4u, 180u, 2u, 1u, 4u, 2u), 180000000u, 180000000u, 45000000u, 90000000u);
}

void test_verify_apb1_above_45mhz_is_rejected(void) {
    // 180 MHz / 2 = 90 MHz
    expect_status(make(8000000u, 4u, 180u, 2u, 1u, 2u, 2u), RCC_CONFIG_APB1_TOO_HIGH);
}

void test_verify_apb1_46mhz_is_rejected(void) {
    // 2 MHz * 92 = 184 MHz, / 2 = 92 MHz sysclk, / 2 = 46 MHz on APB1
    expect_status(make(8000000u, 4u, 92u, 2u, 1u, 2u, 1u), RCC_CONFIG_APB1_TOO_HIGH);
}

void test_verify_apb1_one_hz_above_45mhz_is_rejected(void) {
    // 2 195 122 / 2 = 1 097 561 ; * 164 = 180 000 004 ; / 4 = 45 000 001 on APB1 (divider 1)
    expect_status(make(2195122u, 2u, 164u, 4u, 1u, 1u, 1u), RCC_CONFIG_APB1_TOO_HIGH);
}

void test_verify_apb2_one_hz_above_90mhz_is_rejected(void) {
    // 3 956 044 / 2 = 1 978 022 ; * 91 = 180 000 002 ; / 2 = 90 000 001 on APB2 (divider 1)
    expect_status(make(3956044u, 2u, 91u, 2u, 1u, 4u, 1u), RCC_CONFIG_APB2_TOO_HIGH);
}

void test_verify_apb2_exactly_90mhz_is_accepted(void) {
    // 2 MHz * 90 = 180 MHz, / 2 = 90 MHz sysclk; APB1 /2 = 45, APB2 /1 = 90
    expect_ok(make(8000000u, 4u, 90u, 2u, 1u, 2u, 1u), 90000000u, 90000000u, 45000000u, 90000000u);
}

void test_verify_apb2_above_90mhz_is_rejected(void) {
    // 180 MHz / 1
    expect_status(make(8000000u, 4u, 180u, 2u, 1u, 4u, 1u), RCC_CONFIG_APB2_TOO_HIGH);
}

void test_verify_apb2_92mhz_is_rejected(void) {
    // 92 MHz sysclk, APB1 /4 = 23 MHz fine, APB2 /1 = 92 MHz
    expect_status(make(8000000u, 4u, 92u, 2u, 1u, 4u, 1u), RCC_CONFIG_APB2_TOO_HIGH);
}

/* ---------------------------------------------------------------- */
/* which rule wins when several are broken                           */
/* ---------------------------------------------------------------- */

void test_verify_reports_the_first_broken_rule(void) {
    // HSE zero beats everything else
    expect_status(make(0u, 0u, 0u, 0u, 0u, 0u, 0u), RCC_CONFIG_HSE_ZERO);
    // M beats N
    expect_status(make(8000000u, 0u, 0u, 0u, 0u, 0u, 0u), RCC_CONFIG_PLLM_RANGE);
    // N beats P
    expect_status(make(8000000u, 4u, 0u, 0u, 0u, 0u, 0u), RCC_CONFIG_PLLN_RANGE);
    // P beats the VCO checks
    expect_status(make(8000000u, 4u, 180u, 5u, 0u, 0u, 0u), RCC_CONFIG_PLLP_INVALID);
    // sysclk beats the dividers
    expect_status(make(8000000u, 4u, 181u, 2u, 0u, 0u, 0u), RCC_CONFIG_SYSCLK_TOO_HIGH);
    // AHB divider beats APB1
    expect_status(make(8000000u, 4u, 180u, 2u, 3u, 3u, 3u), RCC_CONFIG_AHB_DIV_INVALID);
    // APB1 divider beats APB2 divider
    expect_status(make(8000000u, 4u, 180u, 2u, 1u, 3u, 3u), RCC_CONFIG_APB1_DIV_INVALID);
    // APB2 divider beats the APB limits
    expect_status(make(8000000u, 4u, 180u, 2u, 1u, 1u, 3u), RCC_CONFIG_APB2_DIV_INVALID);
}

int main(void) {
    UNITY_BEGIN();

    RUN_TEST(test_verify_our_180mhz_config);
    RUN_TEST(test_verify_the_180mhz_macro_is_valid);
    RUN_TEST(test_verify_84mhz_config);
    RUN_TEST(test_verify_divides_before_it_multiplies);
    RUN_TEST(test_verify_each_valid_p_value);

    RUN_TEST(test_verify_null_config_is_rejected);
    RUN_TEST(test_verify_null_output_is_rejected);
    RUN_TEST(test_verify_hse_zero_is_rejected);

    RUN_TEST(test_verify_pllm_zero_is_rejected_without_dividing_by_zero);
    RUN_TEST(test_verify_pllm_one_is_rejected);
    RUN_TEST(test_verify_pllm_64_is_rejected);
    RUN_TEST(test_verify_pllm_2_is_accepted);

    RUN_TEST(test_verify_plln_49_is_rejected_even_though_vco_is_also_low);
    RUN_TEST(test_verify_plln_50_is_accepted);
    RUN_TEST(test_verify_plln_432_is_accepted);
    RUN_TEST(test_verify_plln_433_is_rejected);

    RUN_TEST(test_verify_invalid_p_values_are_rejected);

    RUN_TEST(test_verify_vco_input_above_2mhz_is_rejected);
    RUN_TEST(test_verify_vco_input_exactly_2mhz_is_accepted);
    RUN_TEST(test_verify_vco_input_exactly_1mhz_is_accepted);
    RUN_TEST(test_verify_vco_input_below_1mhz_is_rejected);
    RUN_TEST(test_verify_vco_input_one_hz_below_1mhz_is_rejected);
    RUN_TEST(test_verify_vco_input_one_hz_above_2mhz_is_rejected);

    RUN_TEST(test_verify_vco_output_99mhz_is_rejected);
    RUN_TEST(test_verify_vco_output_one_hz_below_100mhz_is_rejected);
    RUN_TEST(test_verify_vco_output_100mhz_is_accepted);
    RUN_TEST(test_verify_vco_output_432mhz_is_accepted);
    RUN_TEST(test_verify_vco_output_434mhz_is_rejected);

    RUN_TEST(test_verify_sysclk_181mhz_is_rejected);
    RUN_TEST(test_verify_sysclk_one_hz_above_180mhz_is_rejected);
    RUN_TEST(test_verify_sysclk_exactly_180mhz_with_a_different_crystal_is_accepted);
    RUN_TEST(test_verify_sysclk_216mhz_is_rejected);

    RUN_TEST(test_verify_valid_ahb_dividers_are_accepted);
    RUN_TEST(test_verify_invalid_ahb_dividers_are_rejected);

    RUN_TEST(test_verify_valid_apb_dividers_are_accepted);
    RUN_TEST(test_verify_invalid_apb1_dividers_are_rejected);
    RUN_TEST(test_verify_invalid_apb2_dividers_are_rejected);
    RUN_TEST(test_verify_apb1_exactly_45mhz_is_accepted);
    RUN_TEST(test_verify_apb1_above_45mhz_is_rejected);
    RUN_TEST(test_verify_apb1_46mhz_is_rejected);
    RUN_TEST(test_verify_apb1_one_hz_above_45mhz_is_rejected);
    RUN_TEST(test_verify_apb2_one_hz_above_90mhz_is_rejected);
    RUN_TEST(test_verify_apb2_exactly_90mhz_is_accepted);
    RUN_TEST(test_verify_apb2_above_90mhz_is_rejected);
    RUN_TEST(test_verify_apb2_92mhz_is_rejected);

    RUN_TEST(test_verify_reports_the_first_broken_rule);

    return UNITY_END();
}
