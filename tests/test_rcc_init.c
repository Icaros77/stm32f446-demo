//
// Tests for the config-driven clock setup:
//   RCC_INIT_STATUS_CODE rcc_clock_init(RCC_TypeDef *rcc, FLASH_TypeDef *flash,
//                                       PWR_TypeDef *pwr, const RCC_Config *config,
//                                       RCC_Clocks *out)
//
// Contract these tests define:
//
//  1. VALIDATE FIRST. rcc_config_verify() runs before any register is touched.
//     A bad config, or any NULL argument, returns RCC_CONFIG_INVALID, leaves rcc,
//     flash and pwr exactly as they were, and leaves *out untouched.
//
//  2. SEQUENCE (each step must succeed before the next one starts):
//       a. PWR clock on (APB1ENR.PWREN), voltage scale 1 (PWR_CR.VOS = 0b11)
//       b. over-drive (ODEN, wait ODRDY, ODSWEN, wait ODSWRDY), ONLY when
//          hclk > 168 MHz. At or below 168 MHz these steps are skipped entirely.
//       c. HSE on in bypass mode (the Nucleo gets its 8 MHz from the ST-Link),
//          wait HSERDY
//       d. flash latency + prefetch + both caches
//       e. bus prescalers (HPRE, PPRE1, PPRE2), then PLL M, N, P, source = HSE
//       f. PLL on, wait PLLRDY
//       g. SW = PLL, wait SWS = PLL
//     The prescalers are set BEFORE the switch, so no bus is ever overclocked
//     for an instant, and the flash latency is raised BEFORE the switch, so the
//     flash is never read too fast.
//
//  3. FLASH WAIT STATES depend on hclk (not sysclk), one per started 30 MHz:
//          wait_states = (hclk_hz - 1) / 30 MHz        (30 MHz -> 0, 30.000001 -> 1)
//
//  4. Register encodings (hand-computed from the reference manual):
//       PLLCFGR: M [5:0], N [14:6], P [17:16] (2->0, 4->1, 6->2, 8->3), SRC [22] = 1 for HSE
//       CFGR   : HPRE [7:4]  1->0 2->8 4->9 8->10 16->11 64->12 128->13 256->14 512->15
//                PPRE1 [12:10], PPRE2 [15:13]:  1->0 2->4 4->5 8->6 16->7
//
//  5. On success, *out holds the clocks read back from the registers
//     (rcc_clocks_read), and they equal what rcc_config_verify() computed.
//
//  6. Every register is changed with read-modify-write, never plain "=".
//
// The fake registers never change on their own, so each test presets the "ready"
// flags of the waits that must succeed (see preset_ready()). A flag that is NOT
// preset makes that wait time out, which is how the error paths are reached.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "unity.h"

#include "stm32f4xx.h"
#include "rcc.h"

static RCC_TypeDef rcc;
static FLASH_TypeDef flash;
static PWR_TypeDef pwr;

static const RCC_TypeDef rcc_zero;
static const FLASH_TypeDef flash_zero;
static const PWR_TypeDef pwr_zero;

void setUp(void) {
    rcc = (RCC_TypeDef){0};
    flash = (FLASH_TypeDef){0};
    pwr = (PWR_TypeDef){0};
}
void tearDown(void) {}

/* ---------------------------------------------------------------- */
/* helpers                                                           */
/* ---------------------------------------------------------------- */

static RCC_Config make(uint32_t hse, uint32_t m, uint32_t n, uint32_t p,
                       uint32_t ahb, uint32_t apb1, uint32_t apb2) {
    return (RCC_Config){
        .hse_hz = hse, .pllm = m, .plln = n, .pllp = p,
        .ahb_div = ahb, .apb1_div = apb1, .apb2_div = apb2,
    };
}

#define SENTINEL ((RCC_Clocks){0xAAAAAAAAu, 0xBBBBBBBBu, 0xCCCCCCCCu, 0xDDDDDDDDu})

static void expect_out_untouched(const RCC_Clocks *c) {
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(0xAAAAAAAAu, c->sysclk_hz, "out.sysclk_hz touched");
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(0xBBBBBBBBu, c->hclk_hz,   "out.hclk_hz touched");
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(0xCCCCCCCCu, c->apb1_hz,   "out.apb1_hz touched");
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(0xDDDDDDDDu, c->apb2_hz,   "out.apb2_hz touched");
}

static void expect_registers_untouched(void) {
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(&rcc_zero,   &rcc,   sizeof rcc,   "RCC touched");
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(&flash_zero, &flash, sizeof flash, "FLASH touched");
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(&pwr_zero,   &pwr,   sizeof pwr,   "PWR touched");
}

// Make every wait succeed. Over-drive flags only when the config needs them, so a
// config that must NOT use over-drive proves it by succeeding without them.
static void preset_ready(bool overdrive) {
    if (overdrive) {
        pwr.CSR |= PWR_CSR_ODRDY_Msk | PWR_CSR_ODSWRDY_Msk;
    }
    rcc.CR |= RCC_CR_HSERDY | RCC_CR_PLLRDY;
    rcc.CFGR = (rcc.CFGR & ~(0x3u << 2)) | (0x2u << 2);     // SWS = PLL
}

// Run with everything ready.
static RCC_INIT_STATUS_CODE run(RCC_Config cfg, bool overdrive, RCC_Clocks *out) {
    preset_ready(overdrive);
    return rcc_clock_init(&rcc, &flash, &pwr, &cfg, out);
}

static uint32_t latency(void) { return flash.ACR & 0xFu; }

/* ---------------------------------------------------------------- */
/* our board: 8 MHz HSE -> 180 / 180 / 45 / 90 MHz                    */
/* ---------------------------------------------------------------- */

void test_init_180mhz_returns_ok(void) {
    RCC_Clocks c = SENTINEL;
    TEST_ASSERT_EQUAL_INT(RCC_OK, run(RCC_CONFIG_180MHZ, true, &c));
}

void test_init_180mhz_reports_the_clocks_read_back(void) {
    RCC_Clocks c = SENTINEL;
    TEST_ASSERT_EQUAL_INT(RCC_OK, run(RCC_CONFIG_180MHZ, true, &c));
    TEST_ASSERT_EQUAL_UINT32(180000000u, c.sysclk_hz);
    TEST_ASSERT_EQUAL_UINT32(180000000u, c.hclk_hz);
    TEST_ASSERT_EQUAL_UINT32(45000000u,  c.apb1_hz);
    TEST_ASSERT_EQUAL_UINT32(90000000u,  c.apb2_hz);
}

void test_init_180mhz_enables_the_pwr_clock(void) {
    RCC_Clocks c = SENTINEL;
    rcc.APB1ENR = 0x1u;                         // another clock already on
    TEST_ASSERT_EQUAL_INT(RCC_OK, run(RCC_CONFIG_180MHZ, true, &c));
    TEST_ASSERT_BITS(RCC_APB1ENR_PWREN, RCC_APB1ENR_PWREN, rcc.APB1ENR);
    TEST_ASSERT_BIT_HIGH_MESSAGE(0, rcc.APB1ENR, "read-modify-write lost another enable bit");
}

void test_init_180mhz_selects_voltage_scale_1_and_starts_overdrive(void) {
    RCC_Clocks c = SENTINEL;
    TEST_ASSERT_EQUAL_INT(RCC_OK, run(RCC_CONFIG_180MHZ, true, &c));
    TEST_ASSERT_BITS(0x3u << 14, 0x3u << 14, pwr.CR);       // VOS = 0b11
    TEST_ASSERT_BIT_HIGH_MESSAGE(16, pwr.CR, "ODEN (bit 16)");
    TEST_ASSERT_BIT_HIGH_MESSAGE(17, pwr.CR, "ODSWEN (bit 17)");
}

void test_init_180mhz_sets_flash_latency_5_and_turns_prefetch_and_caches_on(void) {
    RCC_Clocks c = SENTINEL;
    flash.ACR = 0xFu;                           // old latency must be cleared first
    TEST_ASSERT_EQUAL_INT(RCC_OK, run(RCC_CONFIG_180MHZ, true, &c));
    TEST_ASSERT_EQUAL_UINT32(5u, latency());
    TEST_ASSERT_BIT_HIGH_MESSAGE(8,  flash.ACR, "PRFTEN (bit 8)");
    TEST_ASSERT_BIT_HIGH_MESSAGE(9,  flash.ACR, "ICEN (bit 9)");
    TEST_ASSERT_BIT_HIGH_MESSAGE(10, flash.ACR, "DCEN (bit 10)");
}

void test_init_turns_the_hse_on_in_bypass_mode(void) {
    RCC_Clocks c = SENTINEL;
    TEST_ASSERT_EQUAL_INT(RCC_OK, run(RCC_CONFIG_180MHZ, true, &c));
    TEST_ASSERT_BIT_HIGH_MESSAGE(16, rcc.CR, "HSEON (bit 16)");
    TEST_ASSERT_BIT_HIGH_MESSAGE(18, rcc.CR, "HSEBYP (bit 18)");
}

void test_init_180mhz_programs_the_pll_fields(void) {
    RCC_Clocks c = SENTINEL;
    // garbage in M, N, P and source: all of it must be replaced
    rcc.PLLCFGR = 0x0043FFFFu;
    TEST_ASSERT_EQUAL_INT(RCC_OK, run(RCC_CONFIG_180MHZ, true, &c));
    // M=4 | N=180<<6 (0x2D00) | P=/2 -> 0 | SRC=HSE (1<<22)
    TEST_ASSERT_EQUAL_HEX32(0x00402D04u, rcc.PLLCFGR & 0x00437FFFu);
}

void test_init_leaves_the_other_pllcfgr_bits_alone(void) {
    RCC_Clocks c = SENTINEL;
    rcc.PLLCFGR = 0x0F000000u;                  // PLLQ field
    TEST_ASSERT_EQUAL_INT(RCC_OK, run(RCC_CONFIG_180MHZ, true, &c));
    TEST_ASSERT_EQUAL_HEX32(0x0F000000u, rcc.PLLCFGR & 0x0F000000u);
}

void test_init_180mhz_programs_the_bus_prescalers(void) {
    RCC_Clocks c = SENTINEL;
    rcc.CFGR = 0x0000FCF0u;                     // HPRE, PPRE1, PPRE2 all ones
    TEST_ASSERT_EQUAL_INT(RCC_OK, run(RCC_CONFIG_180MHZ, true, &c));
    // HPRE = 0 (/1), PPRE1 = 0b101 (/4) at bit 10, PPRE2 = 0b100 (/2) at bit 13
    TEST_ASSERT_EQUAL_HEX32(0x00009400u, rcc.CFGR & 0x0000FCF0u);
}

void test_init_turns_the_pll_on_and_selects_it_as_system_clock(void) {
    RCC_Clocks c = SENTINEL;
    TEST_ASSERT_EQUAL_INT(RCC_OK, run(RCC_CONFIG_180MHZ, true, &c));
    TEST_ASSERT_BIT_HIGH_MESSAGE(24, rcc.CR, "PLLON (bit 24)");
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(0x2u, rcc.CFGR & 0x3u, "SW must request the PLL");
}

/* ---------------------------------------------------------------- */
/* flash wait states: (hclk - 1) / 30 MHz                             */
/* ---------------------------------------------------------------- */

typedef struct { uint32_t n, p, expected_ws; } WsCase;

void test_init_wait_states_on_every_30mhz_boundary(void) {
    // HSE 8 MHz / M4 = 2 MHz VCO input, so sysclk = 2 * N / P  MHz
    static const WsCase cases[] = {
        {120u, 8u, 0u},     //  30 MHz  exactly on the boundary
        {124u, 8u, 1u},     //  31 MHz
        { 60u, 2u, 1u},     //  60 MHz
        { 61u, 2u, 2u},     //  61 MHz
        { 90u, 2u, 2u},     //  90 MHz
        { 91u, 2u, 3u},     //  91 MHz
        {120u, 2u, 3u},     // 120 MHz
        {121u, 2u, 4u},     // 121 MHz
        {150u, 2u, 4u},     // 150 MHz
        {151u, 2u, 5u},     // 151 MHz
        {168u, 2u, 5u},     // 168 MHz
        {180u, 2u, 5u},     // 180 MHz
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        setUp();
        flash.ACR = 0xFu;
        RCC_Clocks c = SENTINEL;
        bool od = cases[i].n * 2u / cases[i].p > 168u;
        RCC_INIT_STATUS_CODE r = run(make(8000000u, 4u, cases[i].n, cases[i].p, 1u, 4u, 2u), od, &c);
        TEST_ASSERT_EQUAL_INT_MESSAGE(RCC_OK, r, "init failed");
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(cases[i].expected_ws, latency(), "wrong wait states");
    }
}

void test_init_wait_states_follow_hclk_not_sysclk(void) {
    // 180 MHz PLL, AHB /2 -> hclk 90 MHz -> 2 wait states, not 5
    RCC_Clocks c = SENTINEL;
    TEST_ASSERT_EQUAL_INT(RCC_OK, run(make(8000000u, 4u, 180u, 2u, 2u, 4u, 2u), false, &c));
    TEST_ASSERT_EQUAL_UINT32(2u, latency());
    // AHB /4 -> 45 MHz -> 1 wait state
    setUp();
    TEST_ASSERT_EQUAL_INT(RCC_OK, run(make(8000000u, 4u, 180u, 2u, 4u, 4u, 2u), false, &c));
    TEST_ASSERT_EQUAL_UINT32(1u, latency());
    // AHB /8 -> 22.5 MHz -> 0 wait states
    setUp();
    TEST_ASSERT_EQUAL_INT(RCC_OK, run(make(8000000u, 4u, 180u, 2u, 8u, 4u, 2u), false, &c));
    TEST_ASSERT_EQUAL_UINT32(0u, latency());
}

void test_init_wait_states_clear_the_old_latency_field(void) {
    RCC_Clocks c = SENTINEL;
    flash.ACR = 0xFu;
    TEST_ASSERT_EQUAL_INT(RCC_OK, run(make(8000000u, 4u, 120u, 8u, 1u, 1u, 1u), false, &c));
    TEST_ASSERT_EQUAL_UINT32(0u, latency());
}

/* ---------------------------------------------------------------- */
/* over-drive only above 168 MHz                                      */
/* ---------------------------------------------------------------- */

void test_init_168mhz_does_not_use_overdrive(void) {
    RCC_Clocks c = SENTINEL;
    // no ODRDY / ODSWRDY preset: waiting for them would time out
    TEST_ASSERT_EQUAL_INT(RCC_OK, run(make(8000000u, 4u, 168u, 2u, 1u, 4u, 2u), false, &c));
    TEST_ASSERT_BIT_LOW_MESSAGE(16, pwr.CR, "ODEN must stay off at 168 MHz");
    TEST_ASSERT_BIT_LOW_MESSAGE(17, pwr.CR, "ODSWEN must stay off at 168 MHz");
    TEST_ASSERT_EQUAL_UINT32(168000000u, c.sysclk_hz);
}

void test_init_169mhz_uses_overdrive(void) {
    RCC_Clocks c = SENTINEL;
    TEST_ASSERT_EQUAL_INT(RCC_OK, run(make(8000000u, 4u, 169u, 2u, 1u, 4u, 2u), true, &c));
    TEST_ASSERT_BIT_HIGH(16, pwr.CR);
    TEST_ASSERT_BIT_HIGH(17, pwr.CR);
}

void test_init_168_5mhz_uses_overdrive(void) {
    // 25 MHz / 25 = 1 MHz VCO input, * 337 = 337 MHz, / 2 = 168.5 MHz
    RCC_Clocks c = SENTINEL;
    TEST_ASSERT_EQUAL_INT(RCC_OK, run(make(25000000u, 25u, 337u, 2u, 1u, 4u, 2u), true, &c));
    TEST_ASSERT_BIT_HIGH(16, pwr.CR);
    TEST_ASSERT_BIT_HIGH(17, pwr.CR);
    TEST_ASSERT_EQUAL_UINT32(168500000u, c.sysclk_hz);
    TEST_ASSERT_EQUAL_UINT32(5u, latency());
}

void test_init_overdrive_depends_on_hclk_not_sysclk(void) {
    // 180 MHz sysclk but AHB /2: hclk is 90 MHz, over-drive is not needed
    RCC_Clocks c = SENTINEL;
    TEST_ASSERT_EQUAL_INT(RCC_OK, run(make(8000000u, 4u, 180u, 2u, 2u, 4u, 2u), false, &c));
    TEST_ASSERT_BIT_LOW(16, pwr.CR);
    TEST_ASSERT_BIT_LOW(17, pwr.CR);
    TEST_ASSERT_EQUAL_UINT32(180000000u, c.sysclk_hz);
    TEST_ASSERT_EQUAL_UINT32(90000000u,  c.hclk_hz);
}

/* ---------------------------------------------------------------- */
/* encodings                                                          */
/* ---------------------------------------------------------------- */

void test_init_encodes_every_pllp(void) {
    // vco = 2 MHz * 100 = 200 MHz
    static const struct { uint32_t p, field; uint32_t sys; } cases[] = {
        {2u, 0u, 100000000u}, {4u, 1u, 50000000u}, {6u, 2u, 33333333u}, {8u, 3u, 25000000u},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        setUp();
        RCC_Clocks c = SENTINEL;
        TEST_ASSERT_EQUAL_INT_MESSAGE(RCC_OK, run(make(8000000u, 4u, 100u, cases[i].p, 1u, 4u, 2u), false, &c),
                                      "init failed");
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(cases[i].field, (rcc.PLLCFGR >> 16) & 0x3u, "PLLP field");
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(cases[i].sys, c.sysclk_hz, "sysclk");
    }
}

void test_init_encodes_every_ahb_divider(void) {
    static const struct { uint32_t div, field; } cases[] = {
        {1u, 0x0u}, {2u, 0x8u}, {4u, 0x9u}, {8u, 0xAu}, {16u, 0xBu},
        {64u, 0xCu}, {128u, 0xDu}, {256u, 0xEu}, {512u, 0xFu},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        setUp();
        RCC_Clocks c = SENTINEL;
        rcc.CFGR = 0x000000F0u;                 // old HPRE = all ones
        RCC_Config cfg = make(8000000u, 4u, 180u, 2u, cases[i].div, 4u, 2u);
        bool od = (180000000u / cases[i].div) > 168000000u;
        TEST_ASSERT_EQUAL_INT_MESSAGE(RCC_OK, run(cfg, od, &c), "init failed");
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(cases[i].field, (rcc.CFGR >> 4) & 0xFu, "HPRE field");
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(180000000u / cases[i].div, c.hclk_hz, "hclk");
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(180000000u / cases[i].div / 4u, c.apb1_hz, "apb1");
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(180000000u / cases[i].div / 2u, c.apb2_hz, "apb2");
    }
}

void test_init_encodes_every_apb_divider(void) {
    static const struct { uint32_t div, field; } cases[] = {
        {1u, 0x0u}, {2u, 0x4u}, {4u, 0x5u}, {8u, 0x6u}, {16u, 0x7u},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        setUp();
        RCC_Clocks c = SENTINEL;
        rcc.CFGR = 0x0000FC00u;                 // old PPRE1 and PPRE2 = all ones
        // AHB /16 keeps both APB buses below their limits for every divider
        RCC_Config cfg = make(8000000u, 4u, 180u, 2u, 16u, cases[i].div, cases[i].div);
        TEST_ASSERT_EQUAL_INT_MESSAGE(RCC_OK, run(cfg, false, &c), "init failed");
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(cases[i].field, (rcc.CFGR >> 10) & 0x7u, "PPRE1 field");
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(cases[i].field, (rcc.CFGR >> 13) & 0x7u, "PPRE2 field");
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(11250000u / cases[i].div, c.apb1_hz, "apb1");
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(11250000u / cases[i].div, c.apb2_hz, "apb2");
    }
}

/* ---------------------------------------------------------------- */
/* a second board: 25 MHz HSE -> 84 MHz                               */
/* ---------------------------------------------------------------- */

void test_init_25mhz_hse_to_84mhz(void) {
    // 25 MHz / 25 = 1 MHz, * 336 = 336 MHz, / 4 = 84 MHz; apb1 /2 = 42, apb2 /1 = 84
    RCC_Clocks c = SENTINEL;
    TEST_ASSERT_EQUAL_INT(RCC_OK, run(make(25000000u, 25u, 336u, 4u, 1u, 2u, 1u), false, &c));
    // M=25 (0x19) | N=336<<6 (0x5400) | P=/4 -> 1<<16 | SRC=HSE 1<<22
    TEST_ASSERT_EQUAL_HEX32(0x00415419u, rcc.PLLCFGR & 0x00437FFFu);
    TEST_ASSERT_EQUAL_UINT32(2u, latency());                // 84 MHz -> 2 wait states
    TEST_ASSERT_EQUAL_UINT32(84000000u, c.sysclk_hz);
    TEST_ASSERT_EQUAL_UINT32(84000000u, c.hclk_hz);
    TEST_ASSERT_EQUAL_UINT32(42000000u, c.apb1_hz);
    TEST_ASSERT_EQUAL_UINT32(84000000u, c.apb2_hz);
}

void test_init_reports_exactly_what_config_verify_computes(void) {
    static const RCC_Config cfgs[] = {
        {8000000u, 4u, 180u, 2u, 1u, 4u, 2u},
        {8000000u, 4u, 168u, 2u, 1u, 4u, 2u},
        {8000000u, 4u, 100u, 6u, 2u, 2u, 1u},
        {25000000u, 25u, 336u, 4u, 1u, 2u, 1u},
        {8000000u, 8u, 336u, 8u, 4u, 1u, 1u},
    };
    for (size_t i = 0; i < sizeof cfgs / sizeof cfgs[0]; i++) {
        setUp();
        RCC_Clocks want = {0};
        TEST_ASSERT_EQUAL_INT_MESSAGE(RCC_CONFIG_OK, rcc_config_verify(&cfgs[i], &want), "bad test config");
        RCC_Clocks got = SENTINEL;
        bool od = want.hclk_hz > 168000000u;
        TEST_ASSERT_EQUAL_INT_MESSAGE(RCC_OK, run(cfgs[i], od, &got), "init failed");
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(want.sysclk_hz, got.sysclk_hz, "sysclk");
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(want.hclk_hz,   got.hclk_hz,   "hclk");
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(want.apb1_hz,   got.apb1_hz,   "apb1");
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(want.apb2_hz,   got.apb2_hz,   "apb2");
    }
}

/* ---------------------------------------------------------------- */
/* invalid input: nothing is touched                                  */
/* ---------------------------------------------------------------- */

void test_init_rejects_an_invalid_config_without_touching_anything(void) {
    static const RCC_Config bad[] = {
        {0u,        4u, 180u, 2u, 1u, 4u, 2u},      // HSE zero
        {8000000u,  1u, 180u, 2u, 1u, 4u, 2u},      // M out of range
        {8000000u,  4u, 216u, 2u, 1u, 4u, 2u},      // sysclk 216 MHz
        {8000000u,  4u, 180u, 3u, 1u, 4u, 2u},      // P = 3
        {8000000u,  4u, 180u, 2u, 3u, 4u, 2u},      // AHB /3
        {8000000u,  4u, 180u, 2u, 1u, 2u, 2u},      // APB1 90 MHz
        {8000000u,  4u, 180u, 2u, 1u, 4u, 1u},      // APB2 180 MHz
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        setUp();
        RCC_Clocks c = SENTINEL;
        preset_ready(true);
        // the presets are "touched" registers on purpose: remember them
        RCC_TypeDef rcc_before = rcc;
        FLASH_TypeDef flash_before = flash;
        PWR_TypeDef pwr_before = pwr;
        TEST_ASSERT_EQUAL_INT_MESSAGE(RCC_CONFIG_INVALID, rcc_clock_init(&rcc, &flash, &pwr, &bad[i], &c),
                                      "must return RCC_CONFIG_INVALID");
        TEST_ASSERT_EQUAL_MEMORY_MESSAGE(&rcc_before, &rcc, sizeof rcc, "RCC touched");
        TEST_ASSERT_EQUAL_MEMORY_MESSAGE(&flash_before, &flash, sizeof flash, "FLASH touched");
        TEST_ASSERT_EQUAL_MEMORY_MESSAGE(&pwr_before, &pwr, sizeof pwr, "PWR touched");
        expect_out_untouched(&c);
    }
}

void test_init_rejects_null_arguments(void) {
    RCC_Config cfg = RCC_CONFIG_180MHZ;
    RCC_Clocks c = SENTINEL;

    TEST_ASSERT_EQUAL_INT(RCC_CONFIG_INVALID, rcc_clock_init(nullptr, &flash, &pwr, &cfg, &c));
    TEST_ASSERT_EQUAL_INT(RCC_CONFIG_INVALID, rcc_clock_init(&rcc, nullptr, &pwr, &cfg, &c));
    TEST_ASSERT_EQUAL_INT(RCC_CONFIG_INVALID, rcc_clock_init(&rcc, &flash, nullptr, &cfg, &c));
    TEST_ASSERT_EQUAL_INT(RCC_CONFIG_INVALID, rcc_clock_init(&rcc, &flash, &pwr, nullptr, &c));
    TEST_ASSERT_EQUAL_INT(RCC_CONFIG_INVALID, rcc_clock_init(&rcc, &flash, &pwr, &cfg, nullptr));

    expect_registers_untouched();
    expect_out_untouched(&c);
}

/* ---------------------------------------------------------------- */
/* time-outs: each step stops the sequence, in order                  */
/* ---------------------------------------------------------------- */

void test_init_stops_when_overdrive_is_not_ready(void) {
    RCC_Clocks c = SENTINEL;
    // nothing preset: ODRDY never comes
    RCC_Config cfg = RCC_CONFIG_180MHZ;
    TEST_ASSERT_EQUAL_INT(RCC_PWR_CSR_ODRDY_NOT_READY, rcc_clock_init(&rcc, &flash, &pwr, &cfg, &c));
    TEST_ASSERT_BIT_HIGH_MESSAGE(16, pwr.CR, "ODEN was requested");
    TEST_ASSERT_BIT_LOW_MESSAGE(17, pwr.CR, "ODSWEN must wait for ODRDY");
    TEST_ASSERT_BIT_LOW_MESSAGE(16, rcc.CR, "HSE must not start yet");
    TEST_ASSERT_EQUAL_HEX32(0u, flash.ACR);
    expect_out_untouched(&c);
}

void test_init_stops_when_the_overdrive_switch_is_not_ready(void) {
    RCC_Clocks c = SENTINEL;
    pwr.CSR |= PWR_CSR_ODRDY_Msk;
    RCC_Config cfg = RCC_CONFIG_180MHZ;
    TEST_ASSERT_EQUAL_INT(RCC_PWR_CSR_ODSWRDY_NOT_READY, rcc_clock_init(&rcc, &flash, &pwr, &cfg, &c));
    TEST_ASSERT_BIT_HIGH_MESSAGE(17, pwr.CR, "ODSWEN was requested");
    TEST_ASSERT_BIT_LOW_MESSAGE(16, rcc.CR, "HSE must not start yet");
    expect_out_untouched(&c);
}

void test_init_stops_when_the_hse_is_not_ready(void) {
    RCC_Clocks c = SENTINEL;
    pwr.CSR |= PWR_CSR_ODRDY_Msk | PWR_CSR_ODSWRDY_Msk;
    RCC_Config cfg = RCC_CONFIG_180MHZ;
    TEST_ASSERT_EQUAL_INT(RCC_CR_HSERDY_NOT_READY, rcc_clock_init(&rcc, &flash, &pwr, &cfg, &c));
    TEST_ASSERT_BIT_HIGH_MESSAGE(16, rcc.CR, "HSEON was requested");
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(0u, flash.ACR, "flash must not be touched yet");
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(0u, rcc.PLLCFGR, "PLL must not be programmed yet");
    TEST_ASSERT_BIT_LOW_MESSAGE(24, rcc.CR, "PLL must not start");
    expect_out_untouched(&c);
}

void test_init_without_overdrive_stops_at_the_hse_and_never_touches_overdrive(void) {
    RCC_Clocks c = SENTINEL;
    RCC_Config cfg = make(8000000u, 4u, 168u, 2u, 1u, 4u, 2u);
    TEST_ASSERT_EQUAL_INT(RCC_CR_HSERDY_NOT_READY, rcc_clock_init(&rcc, &flash, &pwr, &cfg, &c));
    TEST_ASSERT_BIT_LOW(16, pwr.CR);
    TEST_ASSERT_BIT_LOW(17, pwr.CR);
    expect_out_untouched(&c);
}

void test_init_stops_when_the_pll_is_not_ready_before_switching_to_it(void) {
    RCC_Clocks c = SENTINEL;
    pwr.CSR |= PWR_CSR_ODRDY_Msk | PWR_CSR_ODSWRDY_Msk;
    rcc.CR |= RCC_CR_HSERDY;
    RCC_Config cfg = RCC_CONFIG_180MHZ;
    TEST_ASSERT_EQUAL_INT(RCC_CR_PLLRDY_NOT_READY, rcc_clock_init(&rcc, &flash, &pwr, &cfg, &c));
    // everything the switch depends on is already in place
    TEST_ASSERT_BIT_HIGH_MESSAGE(24, rcc.CR, "PLLON");
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(5u, latency(), "flash latency must be raised BEFORE the switch");
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(0x00402D04u, rcc.PLLCFGR & 0x00437FFFu, "PLL fields");
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(0x00009400u, rcc.CFGR & 0x0000FCF0u,
                                    "prescalers must be set BEFORE the switch");
    // ... but the system clock has not been switched
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(0u, rcc.CFGR & 0x3u, "SW must still select HSI");
    expect_out_untouched(&c);
}

void test_init_stops_when_the_switch_to_the_pll_does_not_complete(void) {
    RCC_Clocks c = SENTINEL;
    pwr.CSR |= PWR_CSR_ODRDY_Msk | PWR_CSR_ODSWRDY_Msk;
    rcc.CR |= RCC_CR_HSERDY | RCC_CR_PLLRDY;     // SWS stays 00 (HSI)
    RCC_Config cfg = RCC_CONFIG_180MHZ;
    TEST_ASSERT_EQUAL_INT(RCC_CFGR_SW_NOT_READY, rcc_clock_init(&rcc, &flash, &pwr, &cfg, &c));
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(0x2u, rcc.CFGR & 0x3u, "the switch was requested");
    expect_out_untouched(&c);
}

/* ---------------------------------------------------------------- */

int main(void) {
    UNITY_BEGIN();

    RUN_TEST(test_init_180mhz_returns_ok);
    RUN_TEST(test_init_180mhz_reports_the_clocks_read_back);
    RUN_TEST(test_init_180mhz_enables_the_pwr_clock);
    RUN_TEST(test_init_180mhz_selects_voltage_scale_1_and_starts_overdrive);
    RUN_TEST(test_init_180mhz_sets_flash_latency_5_and_turns_prefetch_and_caches_on);
    RUN_TEST(test_init_turns_the_hse_on_in_bypass_mode);
    RUN_TEST(test_init_180mhz_programs_the_pll_fields);
    RUN_TEST(test_init_leaves_the_other_pllcfgr_bits_alone);
    RUN_TEST(test_init_180mhz_programs_the_bus_prescalers);
    RUN_TEST(test_init_turns_the_pll_on_and_selects_it_as_system_clock);

    RUN_TEST(test_init_wait_states_on_every_30mhz_boundary);
    RUN_TEST(test_init_wait_states_follow_hclk_not_sysclk);
    RUN_TEST(test_init_wait_states_clear_the_old_latency_field);

    RUN_TEST(test_init_168mhz_does_not_use_overdrive);
    RUN_TEST(test_init_169mhz_uses_overdrive);
    RUN_TEST(test_init_168_5mhz_uses_overdrive);
    RUN_TEST(test_init_overdrive_depends_on_hclk_not_sysclk);

    RUN_TEST(test_init_encodes_every_pllp);
    RUN_TEST(test_init_encodes_every_ahb_divider);
    RUN_TEST(test_init_encodes_every_apb_divider);

    RUN_TEST(test_init_25mhz_hse_to_84mhz);
    RUN_TEST(test_init_reports_exactly_what_config_verify_computes);

    RUN_TEST(test_init_rejects_an_invalid_config_without_touching_anything);
    RUN_TEST(test_init_rejects_null_arguments);

    RUN_TEST(test_init_stops_when_overdrive_is_not_ready);
    RUN_TEST(test_init_stops_when_the_overdrive_switch_is_not_ready);
    RUN_TEST(test_init_stops_when_the_hse_is_not_ready);
    RUN_TEST(test_init_without_overdrive_stops_at_the_hse_and_never_touches_overdrive);
    RUN_TEST(test_init_stops_when_the_pll_is_not_ready_before_switching_to_it);
    RUN_TEST(test_init_stops_when_the_switch_to_the_pll_does_not_complete);

    return UNITY_END();
}
