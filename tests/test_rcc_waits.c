//
// Created by ateco on 26/11/2026.
//

#include <stdlib.h>
#include <stdarg.h>
#include <stddef.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdbool.h>
#include <cmocka.h>

#include "stm32f4xx.h"
#include "rcc.h"

typedef struct {
    RCC_TypeDef rcc;
    FLASH_TypeDef flash;
    PWR_TypeDef pwr;
} fixture_t;

extern void mock_assert(
    const int result, const char *const expression,
    const char *const file, const int line);

void assert_failed(const char *file, int line) {
    mock_assert(0, "ASSERT", file, line);
}

bool __wrap_common_wait_for(const volatile uint32_t *reg, uint32_t mask, uint32_t value, uint32_t countdown) {
    (void)countdown;   // the polling limit is not what these tests are about
    check_expected_ptr(reg);
    check_expected(mask);
    check_expected(value);
    return mock_type(bool);
}

// The whole 180 MHz setup through the config-driven entry point.
static RCC_INIT_STATUS_CODE init_180mhz(RCC_TypeDef *rcc, FLASH_TypeDef *flash, PWR_TypeDef *pwr) {
    RCC_Config cfg = RCC_CONFIG_180MHZ;
    RCC_Clocks out = {0};
    return rcc_clock_init(rcc, flash, pwr, &cfg, &out);
}

static void expect_wait(volatile uint32_t *reg, uint32_t mask, uint32_t value, bool result) {
    expect_value(__wrap_common_wait_for, reg, (uintptr_t)reg);
    expect_value(__wrap_common_wait_for, mask, mask);
    expect_value(__wrap_common_wait_for, value, value);
    will_return(__wrap_common_wait_for, result);
}



static void test_should_fail_when_overdrive_switch_not_ready(void **state) {
    (void)state;
    RCC_TypeDef rcc = {0};
    FLASH_TypeDef flash = {0};
    PWR_TypeDef pwr = {0};

    expect_wait(&pwr.CSR, PWR_CSR_ODRDY_Msk,   PWR_CSR_ODRDY_Msk,   true);   // step 1 ok
    expect_wait(&pwr.CSR, PWR_CSR_ODSWRDY_Msk, PWR_CSR_ODSWRDY_Msk, false);  // step 2 times out

    assert_int_equal(init_180mhz(&rcc, &flash, &pwr), RCC_PWR_CSR_ODSWRDY_NOT_READY);
}

static void test_should_fail_when_overdrive_pwr_up_switch_not_ready(void **state) {
    (void)state;
    RCC_TypeDef rcc = {0};
    FLASH_TypeDef flash = {0};
    PWR_TypeDef pwr = {0};

    expect_wait(&pwr.CSR, PWR_CSR_ODRDY_Msk,   PWR_CSR_ODRDY_Msk,   false);

    assert_int_equal(init_180mhz(&rcc, &flash, &pwr), RCC_PWR_CSR_ODRDY_NOT_READY);
}

static void test_should_fail_when_flash_latency_not_set(void **state) {
    (void)state;

    RCC_TypeDef rcc = {0};
    FLASH_TypeDef flash = {0};
    PWR_TypeDef pwr = {0};

    expect_wait(&pwr.CSR, PWR_CSR_ODRDY_Msk,PWR_CSR_ODRDY_Msk, true);
    expect_wait(&pwr.CSR, PWR_CSR_ODSWRDY_Msk, PWR_CSR_ODSWRDY_Msk, true);
    expect_wait(&rcc.CR, RCC_CR_HSERDY, RCC_CR_HSERDY, true);
    expect_wait(&flash.ACR, FLASH_ACR_LATENCY_Msk, 5, false);

    assert_int_equal(init_180mhz(&rcc, &flash, &pwr), RCC_FLASH_ACR_LATENCY_NOT_SET);
}

static void test_should_fail_when_hse_not_ready(void **state) {
    (void)state;

    RCC_TypeDef rcc = {0};
    FLASH_TypeDef flash = {0};
    PWR_TypeDef pwr = {0};

    expect_wait(&pwr.CSR, PWR_CSR_ODRDY_Msk,PWR_CSR_ODRDY_Msk, true);
    expect_wait(&pwr.CSR, PWR_CSR_ODSWRDY_Msk, PWR_CSR_ODSWRDY_Msk, true);
    expect_wait(&rcc.CR, RCC_CR_HSERDY, RCC_CR_HSERDY, false);

    assert_int_equal(init_180mhz(&rcc, &flash, &pwr), RCC_CR_HSERDY_NOT_READY);
}

static void test_should_fail_when_rcc_pll_not_ready(void **state) {
    (void)state;

    RCC_TypeDef rcc = {0};
    FLASH_TypeDef flash = {0};
    PWR_TypeDef pwr = {0};

    expect_wait(&pwr.CSR, PWR_CSR_ODRDY_Msk,PWR_CSR_ODRDY_Msk, true);
    expect_wait(&pwr.CSR, PWR_CSR_ODSWRDY_Msk, PWR_CSR_ODSWRDY_Msk, true);
    expect_wait(&rcc.CR, RCC_CR_HSERDY, RCC_CR_HSERDY, true);
    expect_wait(&flash.ACR, FLASH_ACR_LATENCY_Msk, 5, true);
    expect_wait(&rcc.CR, RCC_CR_PLLRDY, RCC_CR_PLLRDY, false);

    assert_int_equal(init_180mhz(&rcc, &flash, &pwr), RCC_CR_PLLRDY_NOT_READY);

}

static void test_should_fail_when_rcc_cfgr_sw_not_ready(void **state) {
    (void)state;

    RCC_TypeDef rcc = {0};
    FLASH_TypeDef flash = {0};
    PWR_TypeDef pwr = {0};

    expect_wait(&pwr.CSR, PWR_CSR_ODRDY_Msk,PWR_CSR_ODRDY_Msk, true);
    expect_wait(&pwr.CSR, PWR_CSR_ODSWRDY_Msk, PWR_CSR_ODSWRDY_Msk, true);
    expect_wait(&rcc.CR, RCC_CR_HSERDY, RCC_CR_HSERDY, true);
    expect_wait(&flash.ACR, FLASH_ACR_LATENCY_Msk, 5, true);
    expect_wait(&rcc.CR, RCC_CR_PLLRDY, RCC_CR_PLLRDY, true);
    expect_wait(&rcc.CFGR, (0b11u << 2), (0b10u << 2), false);

    assert_int_equal(init_180mhz(&rcc, &flash, &pwr), RCC_CFGR_SW_NOT_READY);
}

static void test_should_succeed(void **state) {
    (void)state;

    RCC_TypeDef rcc = {0};
    FLASH_TypeDef flash = {0};
    PWR_TypeDef pwr = {0};

    expect_wait(&pwr.CSR, PWR_CSR_ODRDY_Msk,PWR_CSR_ODRDY_Msk, true);
    expect_wait(&pwr.CSR, PWR_CSR_ODSWRDY_Msk, PWR_CSR_ODSWRDY_Msk, true);
    expect_wait(&rcc.CR, RCC_CR_HSERDY, RCC_CR_HSERDY, true);
    expect_wait(&flash.ACR, FLASH_ACR_LATENCY_Msk, 5, true);
    expect_wait(&rcc.CR, RCC_CR_PLLRDY, RCC_CR_PLLRDY, true);
    expect_wait(&rcc.CFGR, (0b11u << 2), (0b10u << 2), true);

    assert_int_equal(init_180mhz(&rcc, &flash, &pwr), RCC_OK);
}

static void test_should_not_wait_for_overdrive_at_168mhz(void **state) {
    (void)state;

    RCC_TypeDef rcc = {0};
    FLASH_TypeDef flash = {0};
    PWR_TypeDef pwr = {0};
    RCC_Config cfg = RCC_CONFIG_180MHZ;
    cfg.plln = 168u;
    RCC_Clocks out = {0};

    // no ODRDY / ODSWRDY wait: an unexpected call to the mock fails the test
    expect_wait(&rcc.CR, RCC_CR_HSERDY, RCC_CR_HSERDY, true);
    expect_wait(&flash.ACR, FLASH_ACR_LATENCY_Msk, 5, true);
    expect_wait(&rcc.CR, RCC_CR_PLLRDY, RCC_CR_PLLRDY, true);
    expect_wait(&rcc.CFGR, (0b11u << 2), (0b10u << 2), true);

    assert_int_equal(rcc_clock_init(&rcc, &flash, &pwr, &cfg, &out), RCC_OK);
}

static void test_should_use_one_wait_state_per_30mhz_of_hclk(void **state) {
    (void)state;

    RCC_TypeDef rcc = {0};
    FLASH_TypeDef flash = {0};
    PWR_TypeDef pwr = {0};
    RCC_Config cfg = RCC_CONFIG_180MHZ;
    cfg.plln = 60u;                      // 60 MHz: exactly on the boundary, 1 wait state
    RCC_Clocks out = {0};

    expect_wait(&rcc.CR, RCC_CR_HSERDY, RCC_CR_HSERDY, true);
    expect_wait(&flash.ACR, FLASH_ACR_LATENCY_Msk, 1, false);

    assert_int_equal(rcc_clock_init(&rcc, &flash, &pwr, &cfg, &out), RCC_FLASH_ACR_LATENCY_NOT_SET);
}

int main(void) {
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_should_fail_when_overdrive_switch_not_ready),
        cmocka_unit_test(test_should_fail_when_overdrive_pwr_up_switch_not_ready),
        cmocka_unit_test(test_should_fail_when_hse_not_ready),
        cmocka_unit_test(test_should_fail_when_flash_latency_not_set),
        cmocka_unit_test(test_should_fail_when_rcc_pll_not_ready),
        cmocka_unit_test(test_should_fail_when_rcc_cfgr_sw_not_ready),
        cmocka_unit_test(test_should_succeed),
        cmocka_unit_test(test_should_not_wait_for_overdrive_at_168mhz),
        cmocka_unit_test(test_should_use_one_wait_state_per_30mhz_of_hclk)
    };
    return cmocka_run_group_tests(tests, nullptr, nullptr);
}