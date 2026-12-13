//
// Tests for decoding the clock tree from the RCC registers:
//   bool rcc_clocks_read(const RCC_TypeDef *rcc, uint32_t hse_hz, RCC_Clocks *out)
//
// with, in rcc.h:
//   typedef struct { uint32_t sysclk_hz; uint32_t hclk_hz;
//                    uint32_t apb1_hz;   uint32_t apb2_hz; } RCC_Clocks;
//
// Test naming convention:  test_<function>_<situation>_<what must be true>
//
// Register fields (reference manual, RCC_CFGR and RCC_PLLCFGR), all literals below
// are worked out by hand from these positions:
//   CFGR   : SW [1:0]   SWS [3:2]   HPRE [7:4]   PPRE1 [12:10]   PPRE2 [15:13]
//   PLLCFGR: PLLM [5:0] PLLN [14:6] PLLP [17:16] PLLSRC [22]  (0 = HSI, 1 = HSE)
//
// Rules these tests define:
//  - the system clock source is SWS (the STATUS, what the chip really runs on),
//    not SW (what was requested):  00 HSI = 16 MHz,  01 HSE = hse_hz,  10 PLL
//  - PLL output = (input / PLLM) * PLLN / P, computed in exactly that order
//    (dividing first keeps the intermediate numbers inside 32 bits)
//        input = HSE (hse_hz) if PLLSRC = 1, else HSI (16 MHz)
//        PLLP encoding: 00 -> 2, 01 -> 4, 10 -> 6, 11 -> 8
//  - HPRE:  0xxx -> /1, 1000 -> /2, 1001 -> /4, 1010 -> /8, 1011 -> /16,
//           1100 -> /64, 1101 -> /128, 1110 -> /256, 1111 -> /512
//    PPRE1/PPRE2: 0xx -> /1, 100 -> /2, 101 -> /4, 110 -> /8, 111 -> /16
//    hclk = sysclk / HPRE ; apb1 = hclk / PPRE1 ; apb2 = hclk / PPRE2
//  - returns false and leaves *out untouched when the registers cannot be decoded:
//      SWS = 11 (not supported here), PLLM < 2 (invalid), or the HSE is needed
//      (SWS = 01, or PLL with PLLSRC = 1) but hse_hz is 0

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "unity.h"

#include "stm32f4xx.h"
#include "rcc.h"

static RCC_TypeDef rcc;

void setUp(void) {
    rcc = (RCC_TypeDef){0};
}
void tearDown(void) {}

static void expect_clocks(uint32_t hse_hz, uint32_t sys, uint32_t hclk,
                          uint32_t apb1, uint32_t apb2) {
    RCC_Clocks c = {0};
    TEST_ASSERT_TRUE(rcc_clocks_read(&rcc, hse_hz, &c));
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(sys,  c.sysclk_hz, "sysclk_hz");
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(hclk, c.hclk_hz,   "hclk_hz");
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(apb1, c.apb1_hz,   "apb1_hz");
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(apb2, c.apb2_hz,   "apb2_hz");
}

static void expect_rejected(uint32_t hse_hz) {
    RCC_Clocks c = {0xAAAAAAAAu, 0xBBBBBBBBu, 0xCCCCCCCCu, 0xDDDDDDDDu};
    TEST_ASSERT_FALSE(rcc_clocks_read(&rcc, hse_hz, &c));
    TEST_ASSERT_EQUAL_UINT32(0xAAAAAAAAu, c.sysclk_hz);
    TEST_ASSERT_EQUAL_UINT32(0xBBBBBBBBu, c.hclk_hz);
    TEST_ASSERT_EQUAL_UINT32(0xCCCCCCCCu, c.apb1_hz);
    TEST_ASSERT_EQUAL_UINT32(0xDDDDDDDDu, c.apb2_hz);
}

/* ---------------------------------------------------------------- */
/* system clock source                                               */
/* ---------------------------------------------------------------- */

void test_clocks_reset_state_runs_on_hsi_16mhz(void) {
    // CFGR = 0 after reset: SWS = 00 = HSI, every prescaler 1
    expect_clocks(8000000u, 16000000u, 16000000u, 16000000u, 16000000u);
}

void test_clocks_hse_as_system_clock(void) {
    rcc.CFGR = 0x00000004u;                    // SWS = 01 = HSE
    expect_clocks(8000000u, 8000000u, 8000000u, 8000000u, 8000000u);
}

void test_clocks_source_comes_from_sws_not_from_sw(void) {
    rcc.CFGR = 0x00000002u;                    // SW = 10 requested PLL, SWS still 00 = HSI
    expect_clocks(8000000u, 16000000u, 16000000u, 16000000u, 16000000u);
}

void test_clocks_hse_selected_but_hse_unknown_is_rejected(void) {
    rcc.CFGR = 0x00000004u;                    // SWS = HSE
    expect_rejected(0u);
}

void test_clocks_sws_11_is_not_supported(void) {
    rcc.CFGR = 0x0000000Cu;                    // SWS = 11
    expect_rejected(8000000u);
}

/* ---------------------------------------------------------------- */
/* PLL                                                               */
/* ---------------------------------------------------------------- */

void test_clocks_our_board_180mhz(void) {
    // CFGR  : SWS = 10 (0x8), PPRE1 = 101 -> /4 (0x1400), PPRE2 = 100 -> /2 (0x8000)
    //         = 0x0000940A with SW = 10 (0x2)
    // PLLCFGR: M = 4 (0x4), N = 180 -> 180 << 6 = 0x2D00, P = 00 -> /2, SRC = HSE (0x400000)
    //         = 0x00402D04
    // 8 MHz / 4 * 180 / 2 = 180 MHz ; apb1 = 45 MHz ; apb2 = 90 MHz
    rcc.CFGR    = 0x0000940Au;
    rcc.PLLCFGR = 0x00402D04u;
    expect_clocks(8000000u, 180000000u, 180000000u, 45000000u, 90000000u);
}

void test_clocks_pll_from_hsi_84mhz(void) {
    // the classic 84 MHz setup: HSI 16 MHz, M = 16 (0x10), N = 336 -> 336 << 6 = 0x5400,
    // P = 01 -> /4 (0x10000), SRC = HSI (0)  -> PLLCFGR = 0x00015410
    // CFGR: SWS = 10 (0x8), PPRE1 = 100 -> /2 (0x1000), PPRE2 = 000 -> /1 = 0x00001008
    // 16 MHz / 16 * 336 / 4 = 84 MHz ; apb1 = 42 MHz ; apb2 = 84 MHz
    rcc.CFGR    = 0x00001008u;
    rcc.PLLCFGR = 0x00015410u;
    expect_clocks(8000000u, 84000000u, 84000000u, 42000000u, 84000000u);
}

void test_clocks_pll_hsi_source_ignores_hse_value(void) {
    rcc.CFGR    = 0x00001008u;
    rcc.PLLCFGR = 0x00015410u;                 // SRC = HSI
    expect_clocks(0u, 84000000u, 84000000u, 42000000u, 84000000u);   // hse unknown: fine
}

void test_clocks_pll_divides_before_it_multiplies(void) {
    // 25 MHz HSE, M = 25 (0x19), N = 336 (0x5400), P = /4 (0x10000), SRC = HSE (0x400000)
    // = 0x00415419.  25e6 * 336 = 8.4e9 does not fit in 32 bits; 25e6 / 25 * 336 / 4 = 84e6 does.
    rcc.CFGR    = 0x00001008u;
    rcc.PLLCFGR = 0x00415419u;
    expect_clocks(25000000u, 84000000u, 84000000u, 42000000u, 84000000u);
}

void test_clocks_pllp_encoding(void) {
    // 8 MHz HSE, M = 4, N = 180 -> VCO = 360 MHz.   PLLP bits [17:16] = 00, 01, 10, 11
    static const struct { uint32_t pllp_bits; uint32_t sys; } cases[] = {
        { 0u, 180000000u },                    // /2
        { 1u,  90000000u },                    // /4
        { 2u,  60000000u },                    // /6
        { 3u,  45000000u },                    // /8
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        rcc = (RCC_TypeDef){0};
        rcc.CFGR    = 0x00000008u;             // SWS = PLL, all prescalers /1
        rcc.PLLCFGR = 0x00402D04u | (cases[i].pllp_bits << 16);
        RCC_Clocks c = {0};
        TEST_ASSERT_TRUE(rcc_clocks_read(&rcc, 8000000u, &c));
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(cases[i].sys, c.sysclk_hz, "PLLP case");
    }
}

void test_clocks_pll_with_hse_needed_but_unknown_is_rejected(void) {
    rcc.CFGR    = 0x00000008u;
    rcc.PLLCFGR = 0x00402D04u;                 // SRC = HSE
    expect_rejected(0u);
}

void test_clocks_pllm_below_2_is_rejected(void) {
    rcc.CFGR = 0x00000008u;
    rcc.PLLCFGR = 0x00402D00u;                 // M = 0
    expect_rejected(8000000u);
    rcc.PLLCFGR = 0x00402D01u;                 // M = 1
    expect_rejected(8000000u);
}

void test_clocks_pllm_2_is_accepted(void) {
    // 8 MHz / 2 * 100 / 2 = 200 MHz   (N = 100 -> 100 << 6 = 0x1900)
    rcc.CFGR    = 0x00000008u;
    rcc.PLLCFGR = 0x00401902u;
    expect_clocks(8000000u, 200000000u, 200000000u, 200000000u, 200000000u);
}

void test_clocks_pll_unused_when_system_clock_is_hsi(void) {
    rcc.CFGR    = 0x00000000u;                 // running on HSI
    rcc.PLLCFGR = 0x00000000u;                 // PLL registers hold garbage / reset: not decoded
    expect_clocks(8000000u, 16000000u, 16000000u, 16000000u, 16000000u);
}

/* ---------------------------------------------------------------- */
/* prescalers                                                        */
/* ---------------------------------------------------------------- */

void test_clocks_hpre_encoding(void) {
    // sysclk = HSI 16 MHz, HPRE = bits [7:4]
    static const struct { uint32_t hpre; uint32_t hclk; } cases[] = {
        { 0x0u, 16000000u }, { 0x7u, 16000000u },          // 0xxx -> /1
        { 0x8u,  8000000u },                               // /2
        { 0x9u,  4000000u },                               // /4
        { 0xAu,  2000000u },                               // /8
        { 0xBu,  1000000u },                               // /16
        { 0xCu,   250000u },                               // /64
        { 0xDu,   125000u },                               // /128
        { 0xEu,    62500u },                               // /256
        { 0xFu,    31250u },                               // /512
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        rcc = (RCC_TypeDef){0};
        rcc.CFGR = cases[i].hpre << 4;
        RCC_Clocks c = {0};
        TEST_ASSERT_TRUE(rcc_clocks_read(&rcc, 8000000u, &c));
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(16000000u, c.sysclk_hz, "sysclk");
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(cases[i].hclk, c.hclk_hz, "hclk");
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(cases[i].hclk, c.apb1_hz, "apb1 follows hclk");
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(cases[i].hclk, c.apb2_hz, "apb2 follows hclk");
    }
}

void test_clocks_ppre_encoding(void) {
    // hclk = HSI 16 MHz, PPRE = 3 bits: 0xx -> /1, 100 -> /2, 101 -> /4, 110 -> /8, 111 -> /16
    static const struct { uint32_t ppre; uint32_t hz; } cases[] = {
        { 0x0u, 16000000u }, { 0x3u, 16000000u },
        { 0x4u,  8000000u },
        { 0x5u,  4000000u },
        { 0x6u,  2000000u },
        { 0x7u,  1000000u },
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        rcc = (RCC_TypeDef){0};
        rcc.CFGR = cases[i].ppre << 10;                 // PPRE1 only
        RCC_Clocks c = {0};
        TEST_ASSERT_TRUE(rcc_clocks_read(&rcc, 8000000u, &c));
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(cases[i].hz, c.apb1_hz, "apb1");
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(16000000u,   c.apb2_hz, "apb2 untouched");

        rcc = (RCC_TypeDef){0};
        rcc.CFGR = cases[i].ppre << 13;                 // PPRE2 only
        TEST_ASSERT_TRUE(rcc_clocks_read(&rcc, 8000000u, &c));
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(cases[i].hz, c.apb2_hz, "apb2");
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(16000000u,   c.apb1_hz, "apb1 untouched");
    }
}

void test_clocks_prescalers_multiply_together(void) {
    // HSI 16 MHz, HPRE /2 (0x80), PPRE1 /4 (101 << 10 = 0x1400), PPRE2 /8 (110 << 13 = 0xC000)
    rcc.CFGR = 0x80u | 0x1400u | 0xC000u;
    expect_clocks(8000000u, 16000000u, 8000000u, 2000000u, 1000000u);
}

void test_clocks_rejected_call_leaves_a_nonzero_struct_alone_for_every_error_kind(void) {
    rcc.CFGR = 0x0000000Cu;
    expect_rejected(8000000u);

    rcc = (RCC_TypeDef){0};
    rcc.CFGR = 0x00000008u;
    rcc.PLLCFGR = 0x00402D01u;
    expect_rejected(8000000u);

    rcc = (RCC_TypeDef){0};
    rcc.CFGR = 0x00000004u;
    expect_rejected(0u);
}

int main(void) {
    UNITY_BEGIN();

    RUN_TEST(test_clocks_reset_state_runs_on_hsi_16mhz);
    RUN_TEST(test_clocks_hse_as_system_clock);
    RUN_TEST(test_clocks_source_comes_from_sws_not_from_sw);
    RUN_TEST(test_clocks_hse_selected_but_hse_unknown_is_rejected);
    RUN_TEST(test_clocks_sws_11_is_not_supported);

    RUN_TEST(test_clocks_our_board_180mhz);
    RUN_TEST(test_clocks_pll_from_hsi_84mhz);
    RUN_TEST(test_clocks_pll_hsi_source_ignores_hse_value);
    RUN_TEST(test_clocks_pll_divides_before_it_multiplies);
    RUN_TEST(test_clocks_pllp_encoding);
    RUN_TEST(test_clocks_pll_with_hse_needed_but_unknown_is_rejected);
    RUN_TEST(test_clocks_pllm_below_2_is_rejected);
    RUN_TEST(test_clocks_pllm_2_is_accepted);
    RUN_TEST(test_clocks_pll_unused_when_system_clock_is_hsi);

    RUN_TEST(test_clocks_hpre_encoding);
    RUN_TEST(test_clocks_ppre_encoding);
    RUN_TEST(test_clocks_prescalers_multiply_together);
    RUN_TEST(test_clocks_rejected_call_leaves_a_nonzero_struct_alone_for_every_error_kind);

    return UNITY_END();
}
