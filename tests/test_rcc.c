//
// Created by ateco on 25/11/2026.
//

#include <string.h>

#include "unity.h"

#include "stm32f4xx.h"
#include "rcc.h"

static bool expecting_assert = false;


static RCC_TypeDef rcc = {0};
static FLASH_TypeDef flash = {0};
static PWR_TypeDef pwr = {0};

void setUp(void) {
    rcc = (RCC_TypeDef){0};
    flash = (FLASH_TypeDef){0};
    pwr = (PWR_TypeDef){0};
}
void tearDown(void) {}

void assert_failed(const char *file, int line) {
    (void)file; (void)line;

    if (expecting_assert) {
        TEST_ABORT();
    }
    TEST_FAIL_MESSAGE("unexpected ASSERT fired");
}

/* ---------------------------------------------------------------- */
/* rcc_enable_gpioa                                                  */
/* ---------------------------------------------------------------- */

static void test_should_enable_gpioa(void) {
    rcc_enable_gpioa(&rcc);

    TEST_ASSERT_BIT_HIGH(0, rcc.AHB1ENR);
}


/* ---------------------------------------------------------------- */
/* rcc_enable_usart2                                                 */
/*                                                                   */
/* USART2 is on APB1: its clock-enable bit is bit 17 of APB1ENR      */
/* (0x00020000), worked out from the reference manual.               */
/* ---------------------------------------------------------------- */

static void test_enable_usart2_sets_bit_17_of_apb1enr(void) {
    rcc_enable_usart2(&rcc);

    TEST_ASSERT_EQUAL_HEX32(0x00020000u, rcc.APB1ENR);
}

static void test_enable_usart2_keeps_the_other_apb1_clocks_enabled(void) {
    rcc.APB1ENR = 0x10000000u;      // PWREN (bit 28), which the clock setup turns on

    rcc_enable_usart2(&rcc);

    TEST_ASSERT_EQUAL_HEX32(0x10020000u, rcc.APB1ENR);
}

static void test_enable_usart2_does_not_disable_anything_when_all_other_bits_are_set(void) {
    rcc.APB1ENR = 0xFFFDFFFFu;      // every bit except bit 17

    rcc_enable_usart2(&rcc);

    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, rcc.APB1ENR);
}

static void test_enable_usart2_called_twice_gives_the_same_result(void) {
    rcc_enable_usart2(&rcc);
    rcc_enable_usart2(&rcc);

    TEST_ASSERT_EQUAL_HEX32(0x00020000u, rcc.APB1ENR);
}

static void test_enable_usart2_writes_only_apb1enr(void) {
    rcc.AHB1ENR = 0x00000001u;      // GPIOA
    rcc.APB2ENR = 0x00000010u;      // USART1: a different register on purpose
    rcc.CFGR    = 0x0000940Au;
    RCC_TypeDef expected = rcc;
    expected.APB1ENR |= 0x00020000u;

    rcc_enable_usart2(&rcc);

    TEST_ASSERT_EQUAL_MEMORY(&expected, &rcc, sizeof rcc);
}

/* ---------------------------------------------------------------- */
/* rcc_enable_gpioc                                                  */
/*                                                                   */
/* GPIOC is on AHB1: its clock-enable bit is bit 2 of AHB1ENR        */
/* (0x00000004). The user button on PC13 reads as 0 if this is off.  */
/* ---------------------------------------------------------------- */

static void test_enable_gpioc_sets_bit_2_of_ahb1enr(void) {
    rcc_enable_gpioc(&rcc);

    TEST_ASSERT_EQUAL_HEX32(0x00000004u, rcc.AHB1ENR);
}

static void test_enable_gpioc_keeps_gpioa_and_gpiob_enabled(void) {
    rcc.AHB1ENR = 0x00000003u;

    rcc_enable_gpioc(&rcc);

    TEST_ASSERT_EQUAL_HEX32(0x00000007u, rcc.AHB1ENR);
}

static void test_enable_gpioc_does_not_disable_anything_when_all_other_bits_are_set(void) {
    rcc.AHB1ENR = 0xFFFFFFFBu;      // every bit except bit 2

    rcc_enable_gpioc(&rcc);

    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, rcc.AHB1ENR);
}

/* ---------------------------------------------------------------- */
/* rcc_enable_gpiob                                                  */
/*                                                                   */
/* GPIOB is on AHB1: its clock-enable bit is bit 1 of AHB1ENR        */
/* (0x00000002), worked out from the reference manual.               */
/* ---------------------------------------------------------------- */

static void test_enable_gpiob_sets_bit_1_of_ahb1enr(void) {
    rcc_enable_gpiob(&rcc);

    TEST_ASSERT_EQUAL_HEX32(0x00000002u, rcc.AHB1ENR);
}

static void test_enable_gpiob_keeps_gpioa_enabled(void) {
    rcc.AHB1ENR = 0x00000001u;      // GPIOA, already on for the UART pins

    rcc_enable_gpiob(&rcc);

    TEST_ASSERT_EQUAL_HEX32(0x00000003u, rcc.AHB1ENR);
}

static void test_enable_gpiob_does_not_disable_anything_when_all_other_bits_are_set(void) {
    rcc.AHB1ENR = 0xFFFFFFFDu;      // every bit except bit 1

    rcc_enable_gpiob(&rcc);

    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, rcc.AHB1ENR);
}

static void test_enable_gpiob_called_twice_gives_the_same_result(void) {
    rcc_enable_gpiob(&rcc);
    rcc_enable_gpiob(&rcc);

    TEST_ASSERT_EQUAL_HEX32(0x00000002u, rcc.AHB1ENR);
}

static void test_enable_gpiob_writes_only_ahb1enr(void) {
    rcc.APB1ENR = 0x10020000u;      // PWREN and USART2: a different register on purpose
    rcc.APB2ENR = 0x00000010u;
    rcc.CFGR    = 0x0000940Au;
    RCC_TypeDef expected = rcc;
    expected.AHB1ENR |= 0x00000002u;

    rcc_enable_gpiob(&rcc);

    TEST_ASSERT_EQUAL_MEMORY(&expected, &rcc, sizeof rcc);
}

/* ---------------------------------------------------------------- */
/* rcc_enable_i2c1                                                   */
/*                                                                   */
/* I2C1 is on APB1: its clock-enable bit is bit 21 of APB1ENR        */
/* (0x00200000), worked out from the reference manual.               */
/* ---------------------------------------------------------------- */

static void test_enable_i2c1_sets_bit_21_of_apb1enr(void) {
    rcc_enable_i2c1(&rcc);

    TEST_ASSERT_EQUAL_HEX32(0x00200000u, rcc.APB1ENR);
}

static void test_enable_i2c1_keeps_the_other_apb1_clocks_enabled(void) {
    rcc.APB1ENR = 0x10020000u;      // PWREN (bit 28) and USART2 (bit 17)

    rcc_enable_i2c1(&rcc);

    TEST_ASSERT_EQUAL_HEX32(0x10220000u, rcc.APB1ENR);
}

static void test_enable_i2c1_does_not_disable_anything_when_all_other_bits_are_set(void) {
    rcc.APB1ENR = 0xFFDFFFFFu;      // every bit except bit 21

    rcc_enable_i2c1(&rcc);

    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, rcc.APB1ENR);
}

static void test_enable_i2c1_called_twice_gives_the_same_result(void) {
    rcc_enable_i2c1(&rcc);
    rcc_enable_i2c1(&rcc);

    TEST_ASSERT_EQUAL_HEX32(0x00200000u, rcc.APB1ENR);
}

static void test_enable_i2c1_does_not_enable_the_neighbouring_i2c_peripherals(void) {
    rcc_enable_i2c1(&rcc);

    // I2C2 is bit 22, I2C3 is bit 23
    TEST_ASSERT_BIT_LOW(22, rcc.APB1ENR);
    TEST_ASSERT_BIT_LOW(23, rcc.APB1ENR);
}

static void test_enable_i2c1_writes_only_apb1enr(void) {
    rcc.AHB1ENR = 0x00000003u;      // GPIOA and GPIOB
    rcc.APB2ENR = 0x00000010u;      // USART1: a different register on purpose
    rcc.CFGR    = 0x0000940Au;
    RCC_TypeDef expected = rcc;
    expected.APB1ENR |= 0x00200000u;

    rcc_enable_i2c1(&rcc);

    TEST_ASSERT_EQUAL_MEMORY(&expected, &rcc, sizeof rcc);
}

/* ---------------------------------------------------------------- */
/* rcc_mco1_enable                                                   */
/*                                                                   */
/* RCC_CFGR:  MCO1    = bits 22:21  00 HSI, 01 LSE, 10 HSE, 11 PLL   */
/*            MCO1PRE = bits 26:24  0xx none, 100 /2, 101 /3,        */
/*                                  110 /4, 111 /5                   */
/* Expected values below are worked out by hand from those two       */
/* fields, so they do not depend on the enum numbers in rcc.h.       */
/* ---------------------------------------------------------------- */

static void test_mco1_enable_hse_without_divider_keeps_every_other_cfgr_bit(void) {
    rcc.CFGR = 0xFFFFFFFFu;

    rcc_mco1_enable(&rcc, RCC_MCO1_SRC_HSE, RCC_MCO1_DIV_NONE);

    // 26:24 = 000, 22:21 = 10, all the other bits still one
    TEST_ASSERT_EQUAL_HEX32(0xF8DFFFFFu, rcc.CFGR);
}

static void test_mco1_enable_pll_divided_by_5_sets_both_fields(void) {
    rcc.CFGR = 0x00000000u;

    rcc_mco1_enable(&rcc, RCC_MCO1_SRC_PLL, RCC_MCO1_DIV_5);

    // 26:24 = 111, 22:21 = 11
    TEST_ASSERT_EQUAL_HEX32(0x07600000u, rcc.CFGR);
}

static void test_mco1_enable_replaces_the_previous_source_and_prescaler(void) {
    rcc.CFGR = 0x07600000u;                             // currently PLL / 5

    rcc_mco1_enable(&rcc, RCC_MCO1_SRC_HSE, RCC_MCO1_DIV_NONE);

    TEST_ASSERT_EQUAL_HEX32(0x00400000u, rcc.CFGR);     // 11|10 would stay 11, 111|000 would stay 111
}

static void test_mco1_enable_switching_from_pll_to_hsi_clears_both_source_bits(void) {
    rcc.CFGR = 0x00600000u;                             // source 11

    rcc_mco1_enable(&rcc, RCC_MCO1_SRC_HSI, RCC_MCO1_DIV_NONE);

    TEST_ASSERT_EQUAL_HEX32(0x00000000u, rcc.CFGR);     // 00: bit 22 must be cleared too, not just bit 21
}

static void test_mco1_enable_leaves_the_clock_setup_bits_of_cfgr_alone(void) {
    rcc.CFGR = 0x0000940Au;                             // what rcc_clock_init_180mhz leaves behind

    rcc_mco1_enable(&rcc, RCC_MCO1_SRC_PLL, RCC_MCO1_DIV_5);

    TEST_ASSERT_EQUAL_HEX32(0x0760940Au, rcc.CFGR);     // SW, SWS, PPRE1, PPRE2 intact
}

static void test_mco1_enable_maps_every_source_to_its_bit_pattern(void) {
    const struct { RCC_MCO1_SOURCE source; uint32_t expected_cfgr; } table[] = {
        { RCC_MCO1_SRC_HSI, 0x00000000u },              // 00
        { RCC_MCO1_SRC_LSE, 0x00200000u },              // 01
        { RCC_MCO1_SRC_HSE, 0x00400000u },              // 10
        { RCC_MCO1_SRC_PLL, 0x00600000u },              // 11
    };

    for (size_t i = 0; i < sizeof(table) / sizeof(table[0]); i++) {
        rcc.CFGR = 0x00000000u;

        rcc_mco1_enable(&rcc, table[i].source, RCC_MCO1_DIV_NONE);

        TEST_ASSERT_EQUAL_HEX32_MESSAGE(table[i].expected_cfgr, rcc.CFGR, "source -> MCO1 bits 22:21");
    }
}

static void test_mco1_enable_maps_every_prescaler_to_its_bit_pattern(void) {
    const struct { RCC_MCO1_PRESCALER prescaler; uint32_t expected_cfgr; } table[] = {
        { RCC_MCO1_DIV_NONE, 0x00000000u },             // 000
        { RCC_MCO1_DIV_2,    0x04000000u },             // 100
        { RCC_MCO1_DIV_3,    0x05000000u },             // 101
        { RCC_MCO1_DIV_4,    0x06000000u },             // 110
        { RCC_MCO1_DIV_5,    0x07000000u },             // 111
    };

    for (size_t i = 0; i < sizeof(table) / sizeof(table[0]); i++) {
        rcc.CFGR = 0x00000000u;

        rcc_mco1_enable(&rcc, RCC_MCO1_SRC_HSI, table[i].prescaler);

        TEST_ASSERT_EQUAL_HEX32_MESSAGE(table[i].expected_cfgr, rcc.CFGR, "prescaler -> MCO1PRE bits 26:24");
    }
}

static void test_mco1_enable_writes_only_cfgr(void) {
    rcc_mco1_enable(&rcc, RCC_MCO1_SRC_PLL, RCC_MCO1_DIV_5);

    TEST_ASSERT_EQUAL_HEX32(0u, rcc.CR);
    TEST_ASSERT_EQUAL_HEX32(0u, rcc.PLLCFGR);
    TEST_ASSERT_EQUAL_HEX32(0u, rcc.AHB1ENR);
    TEST_ASSERT_EQUAL_HEX32(0u, rcc.APB1ENR);
}



/* ---------------------------------------------------------------- */
/* rcc_enable_tim2                                                   */
/*                                                                   */
/* TIM2 is on APB1: its clock-enable bit is bit 0 of APB1ENR.        */
/* ---------------------------------------------------------------- */

static void test_enable_tim2_sets_bit_0_of_apb1enr(void) {
    rcc_enable_tim2(&rcc);

    TEST_ASSERT_EQUAL_HEX32(0x00000001u, rcc.APB1ENR);
}

static void test_enable_tim2_keeps_the_other_apb1_clocks_enabled(void) {
    rcc.APB1ENR = 0x10200000u;      // PWREN (bit 28) and I2C1 (bit 21)

    rcc_enable_tim2(&rcc);

    TEST_ASSERT_EQUAL_HEX32(0x10200001u, rcc.APB1ENR);
}

static void test_enable_tim2_does_not_enable_the_neighbouring_timers(void) {
    rcc_enable_tim2(&rcc);

    TEST_ASSERT_EQUAL_HEX32(0u, rcc.APB1ENR & 0x0000000Eu);      // TIM3, TIM4, TIM5
}

static void test_enable_tim2_writes_only_apb1enr(void) {
    RCC_TypeDef untouched = {0};
    rcc_enable_tim2(&rcc);
    rcc.APB1ENR = 0;

    TEST_ASSERT_EQUAL_MEMORY(&untouched, &rcc, sizeof rcc);
}

/* ---------------------------------------------------------------- */
/* rcc_enable_dma1                                                   */
/*                                                                   */
/* DMA1 is on AHB1: its clock-enable bit is bit 21 of AHB1ENR        */
/* (0x00200000), worked out from the reference manual.               */
/* ---------------------------------------------------------------- */

static void test_enable_dma1_sets_bit_21_of_ahb1enr(void) {
    rcc_enable_dma1(&rcc);

    TEST_ASSERT_EQUAL_HEX32(0x00200000u, rcc.AHB1ENR);
}

static void test_enable_dma1_keeps_the_other_ahb1_clocks_enabled(void) {
    rcc.AHB1ENR = 0x00400001u;      // DMA2 (bit 22) and GPIOA (bit 0)

    rcc_enable_dma1(&rcc);

    TEST_ASSERT_EQUAL_HEX32(0x00600001u, rcc.AHB1ENR);
}

static void test_enable_dma1_does_not_enable_dma2(void) {
    rcc_enable_dma1(&rcc);

    TEST_ASSERT_EQUAL_HEX32(0u, rcc.AHB1ENR & 0x00400000u);
}

static void test_enable_dma1_writes_only_ahb1enr(void) {
    RCC_TypeDef untouched = {0};
    rcc_enable_dma1(&rcc);
    rcc.AHB1ENR = 0;

    TEST_ASSERT_EQUAL_MEMORY(&untouched, &rcc, sizeof rcc);
}

/* ---------------------------------------------------------------- */
/* rcc_enable_dma2                                                   */
/*                                                                   */
/* DMA2 is on AHB1: its clock-enable bit is bit 22 of AHB1ENR        */
/* (0x00400000), worked out from the reference manual.               */
/* ---------------------------------------------------------------- */

static void test_enable_dma2_sets_bit_22_of_ahb1enr(void) {
    rcc_enable_dma2(&rcc);

    TEST_ASSERT_EQUAL_HEX32(0x00400000u, rcc.AHB1ENR);
}

static void test_enable_dma2_keeps_the_other_ahb1_clocks_enabled(void) {
    rcc.AHB1ENR = 0x00200001u;      // DMA1 (bit 21) and GPIOA (bit 0)

    rcc_enable_dma2(&rcc);

    TEST_ASSERT_EQUAL_HEX32(0x00600001u, rcc.AHB1ENR);
}

static void test_enable_dma2_does_not_enable_dma1(void) {
    rcc_enable_dma2(&rcc);

    TEST_ASSERT_EQUAL_HEX32(0u, rcc.AHB1ENR & 0x00200000u);
}

static void test_enable_dma2_writes_only_ahb1enr(void) {
    RCC_TypeDef untouched = {0};
    rcc_enable_dma2(&rcc);
    rcc.AHB1ENR = 0;

    TEST_ASSERT_EQUAL_MEMORY(&untouched, &rcc, sizeof rcc);
}

/* ---------------------------------------------------------------- */
/* rcc_enable_adc1                                                   */
/*                                                                   */
/* ADC1 is on APB2: its clock-enable bit is bit 8 of APB2ENR         */
/* (0x00000100), worked out from the reference manual. ADC2 is bit 9 */
/* and ADC3 bit 10.                                                  */
/* ---------------------------------------------------------------- */

static void test_enable_adc1_sets_bit_8_of_apb2enr(void) {
    rcc_enable_adc1(&rcc);

    TEST_ASSERT_EQUAL_HEX32(0x00000100u, rcc.APB2ENR);
}

static void test_enable_adc1_keeps_the_other_apb2_clocks_enabled(void) {
    rcc.APB2ENR = 0x00000010u;      // USART1 (bit 4)

    rcc_enable_adc1(&rcc);

    TEST_ASSERT_EQUAL_HEX32(0x00000110u, rcc.APB2ENR);
}

static void test_enable_adc1_does_not_enable_adc2_or_adc3(void) {
    rcc_enable_adc1(&rcc);

    TEST_ASSERT_EQUAL_HEX32(0u, rcc.APB2ENR & 0x00000600u);
}

static void test_enable_adc1_writes_only_apb2enr(void) {
    RCC_TypeDef untouched = {0};
    rcc_enable_adc1(&rcc);
    rcc.APB2ENR = 0;

    TEST_ASSERT_EQUAL_MEMORY(&untouched, &rcc, sizeof rcc);
}

/* ---------------------------------------------------------------- */
/* rcc_enable_adc2 and rcc_enable_tim8                               */
/*                                                                   */
/* Both are on APB2: ADC2 is bit 9 of APB2ENR (0x00000200), TIM8 is  */
/* bit 1 (0x00000002), worked out from the reference manual.         */
/* ---------------------------------------------------------------- */

static void test_enable_adc2_sets_bit_9_of_apb2enr(void) {
    rcc_enable_adc2(&rcc);

    TEST_ASSERT_EQUAL_HEX32(0x00000200u, rcc.APB2ENR);
}

static void test_enable_adc2_keeps_the_other_apb2_clocks_enabled(void) {
    rcc.APB2ENR = 0x00000110u;      // USART1 (bit 4) and ADC1 (bit 8)

    rcc_enable_adc2(&rcc);

    TEST_ASSERT_EQUAL_HEX32(0x00000310u, rcc.APB2ENR);
}

static void test_enable_adc2_writes_only_apb2enr(void) {
    RCC_TypeDef untouched = {0};
    rcc_enable_adc2(&rcc);
    rcc.APB2ENR = 0;

    TEST_ASSERT_EQUAL_MEMORY(&untouched, &rcc, sizeof rcc);
}

static void test_enable_tim8_sets_bit_1_of_apb2enr(void) {
    rcc_enable_tim8(&rcc);

    TEST_ASSERT_EQUAL_HEX32(0x00000002u, rcc.APB2ENR);
}

static void test_enable_tim8_keeps_the_other_apb2_clocks_enabled(void) {
    rcc.APB2ENR = 0x00000300u;      // ADC1 and ADC2

    rcc_enable_tim8(&rcc);

    TEST_ASSERT_EQUAL_HEX32(0x00000302u, rcc.APB2ENR);
}

static void test_enable_tim8_does_not_enable_tim1_or_the_adcs(void) {
    rcc_enable_tim8(&rcc);

    TEST_ASSERT_EQUAL_HEX32(0u, rcc.APB2ENR & 0x00000701u);
}

static void test_enable_tim8_writes_only_apb2enr(void) {
    RCC_TypeDef untouched = {0};
    rcc_enable_tim8(&rcc);
    rcc.APB2ENR = 0;

    TEST_ASSERT_EQUAL_MEMORY(&untouched, &rcc, sizeof rcc);
}

int main(void) {

    UNITY_BEGIN();

    RUN_TEST(test_should_enable_gpioa);

    RUN_TEST(test_enable_usart2_sets_bit_17_of_apb1enr);
    RUN_TEST(test_enable_usart2_keeps_the_other_apb1_clocks_enabled);
    RUN_TEST(test_enable_usart2_does_not_disable_anything_when_all_other_bits_are_set);
    RUN_TEST(test_enable_usart2_called_twice_gives_the_same_result);
    RUN_TEST(test_enable_usart2_writes_only_apb1enr);


    RUN_TEST(test_enable_gpiob_sets_bit_1_of_ahb1enr);
    RUN_TEST(test_enable_gpiob_keeps_gpioa_enabled);
    RUN_TEST(test_enable_gpiob_does_not_disable_anything_when_all_other_bits_are_set);
    RUN_TEST(test_enable_gpiob_called_twice_gives_the_same_result);
    RUN_TEST(test_enable_gpiob_writes_only_ahb1enr);
    RUN_TEST(test_enable_gpioc_sets_bit_2_of_ahb1enr);
    RUN_TEST(test_enable_gpioc_keeps_gpioa_and_gpiob_enabled);
    RUN_TEST(test_enable_gpioc_does_not_disable_anything_when_all_other_bits_are_set);

    RUN_TEST(test_enable_i2c1_sets_bit_21_of_apb1enr);
    RUN_TEST(test_enable_i2c1_keeps_the_other_apb1_clocks_enabled);
    RUN_TEST(test_enable_i2c1_does_not_disable_anything_when_all_other_bits_are_set);
    RUN_TEST(test_enable_i2c1_called_twice_gives_the_same_result);
    RUN_TEST(test_enable_i2c1_does_not_enable_the_neighbouring_i2c_peripherals);
    RUN_TEST(test_enable_i2c1_writes_only_apb1enr);
    RUN_TEST(test_enable_tim2_sets_bit_0_of_apb1enr);
    RUN_TEST(test_enable_tim2_keeps_the_other_apb1_clocks_enabled);
    RUN_TEST(test_enable_tim2_does_not_enable_the_neighbouring_timers);
    RUN_TEST(test_enable_tim2_writes_only_apb1enr);

    RUN_TEST(test_mco1_enable_hse_without_divider_keeps_every_other_cfgr_bit);
    RUN_TEST(test_mco1_enable_pll_divided_by_5_sets_both_fields);
    RUN_TEST(test_mco1_enable_replaces_the_previous_source_and_prescaler);
    RUN_TEST(test_mco1_enable_switching_from_pll_to_hsi_clears_both_source_bits);
    RUN_TEST(test_mco1_enable_leaves_the_clock_setup_bits_of_cfgr_alone);
    RUN_TEST(test_mco1_enable_maps_every_source_to_its_bit_pattern);
    RUN_TEST(test_mco1_enable_maps_every_prescaler_to_its_bit_pattern);
    RUN_TEST(test_mco1_enable_writes_only_cfgr);
    RUN_TEST(test_enable_dma1_sets_bit_21_of_ahb1enr);
    RUN_TEST(test_enable_dma1_keeps_the_other_ahb1_clocks_enabled);
    RUN_TEST(test_enable_dma1_does_not_enable_dma2);
    RUN_TEST(test_enable_dma1_writes_only_ahb1enr);
    RUN_TEST(test_enable_dma2_sets_bit_22_of_ahb1enr);
    RUN_TEST(test_enable_dma2_keeps_the_other_ahb1_clocks_enabled);
    RUN_TEST(test_enable_dma2_does_not_enable_dma1);
    RUN_TEST(test_enable_dma2_writes_only_ahb1enr);
    RUN_TEST(test_enable_adc1_sets_bit_8_of_apb2enr);
    RUN_TEST(test_enable_adc1_keeps_the_other_apb2_clocks_enabled);
    RUN_TEST(test_enable_adc1_does_not_enable_adc2_or_adc3);
    RUN_TEST(test_enable_adc1_writes_only_apb2enr);
    RUN_TEST(test_enable_adc2_sets_bit_9_of_apb2enr);
    RUN_TEST(test_enable_adc2_keeps_the_other_apb2_clocks_enabled);
    RUN_TEST(test_enable_adc2_writes_only_apb2enr);
    RUN_TEST(test_enable_tim8_sets_bit_1_of_apb2enr);
    RUN_TEST(test_enable_tim8_keeps_the_other_apb2_clocks_enabled);
    RUN_TEST(test_enable_tim8_does_not_enable_tim1_or_the_adcs);
    RUN_TEST(test_enable_tim8_writes_only_apb2enr);

    return UNITY_END();
}