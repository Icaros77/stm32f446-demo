#include "unity.h"
#include "stm32f4xx.h"
#include "systick.h"

static SysTick_Type st;

void setUp(void) {
    st = (SysTick_Type){0};
}

void tearDown(void) {}

static void test_init_180mhz_sets_reload_179999(void) {
    TEST_ASSERT_EQUAL(SYSTICK_OK, systick_init(&st, 180000000u));
    TEST_ASSERT_EQUAL_UINT32(179999u, st.LOAD);
}

static void test_init_16mhz_sets_reload_15999(void) {
    TEST_ASSERT_EQUAL(SYSTICK_OK, systick_init(&st, 16000000u));
    TEST_ASSERT_EQUAL_UINT32(15999u, st.LOAD);
}

static void test_init_enables_core_clock_interrupt_and_counter(void) {
    (void)systick_init(&st, 180000000u);

    // bit0 ENABLE, bit1 TICKINT, bit2 CLKSOURCE (processor clock)
    TEST_ASSERT_EQUAL_HEX32(0x7u, st.CTRL);
}

static void test_init_clears_current_value(void) {
    st.VAL = 0x1234u;

    (void)systick_init(&st, 180000000u);

    TEST_ASSERT_EQUAL_UINT32(0u, st.VAL);
}

static void test_init_null_registers_fail(void) {
    TEST_ASSERT_EQUAL(SYSTICK_ERR_ARG, systick_init(nullptr, 180000000u));
}

static void test_init_clock_below_1khz_fails_without_touching_registers(void) {
    st.LOAD = 0xAAu;
    st.VAL = 0xBBu;
    st.CTRL = 0xCCu;

    TEST_ASSERT_EQUAL(SYSTICK_ERR_ARG, systick_init(&st, 999u));
    TEST_ASSERT_EQUAL_UINT32(0xAAu, st.LOAD);
    TEST_ASSERT_EQUAL_UINT32(0xBBu, st.VAL);
    TEST_ASSERT_EQUAL_UINT32(0xCCu, st.CTRL);
}

static void test_init_zero_clock_fails(void) {
    TEST_ASSERT_EQUAL(SYSTICK_ERR_ARG, systick_init(&st, 0u));
}

static void test_init_exactly_1khz_gives_reload_zero(void) {
    TEST_ASSERT_EQUAL(SYSTICK_OK, systick_init(&st, 1000u));
    TEST_ASSERT_EQUAL_UINT32(0u, st.LOAD);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_init_180mhz_sets_reload_179999);
    RUN_TEST(test_init_16mhz_sets_reload_15999);
    RUN_TEST(test_init_enables_core_clock_interrupt_and_counter);
    RUN_TEST(test_init_clears_current_value);
    RUN_TEST(test_init_null_registers_fail);
    RUN_TEST(test_init_clock_below_1khz_fails_without_touching_registers);
    RUN_TEST(test_init_zero_clock_fails);
    RUN_TEST(test_init_exactly_1khz_gives_reload_zero);
    return UNITY_END();
}
