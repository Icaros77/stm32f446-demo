//
// Tests for timer_trigger: a timer that ticks at a fixed rate and says so on its TRGO output.
//
// The "hardware" is a fake TIM_TypeDef. Expected values are worked out by hand from the reference
// manual (RM0390), not taken from the driver:
//   CR1: CEN bit 0 (0x1)
//   CR2: MMS bits 6:4, 0b010 = TRGO on the update event (0x20)
//   EGR: UG bit 0 (0x1), loads PSC and ARR into the running registers at once
// The timer counts PSC + 1 clocks per tick and ARR + 1 ticks per period, so
//   rate = clock / ((PSC + 1) * (ARR + 1))
// With the 180 MHz clock of TIM8 (APB2 at 90 MHz, which is divided, so the timer clock doubles):
//   16 kHz : 180e6 / 16000 = 11250 clocks, PSC 0, ARR 11249, exact
//   8 kHz  : 22500 clocks, PSC 0, ARR 22499, exact
//   44.1 kHz: 4081.6 clocks, rounded to 4082, PSC 0, ARR 4081, gives 44096 Hz
//   1 Hz   : 180e6 clocks, 180e6 / 65536 = 2746.6, so PSC 2746 (divider 2747), and 180e6 / 2747 =
//            65525.99 ticks, rounded to 65526, ARR 65525
//   100 Hz : 1.8e6 clocks, divider 28 (1.8e6 / 65536 = 27.5), 1.8e6 / 28 = 64285.7, ARR 64285

#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "timer_trigger.h"

#define CLOCK_HZ 180000000u

#define SENT_PSC 0xAAAAu
#define SENT_ARR 0xBBBBu
#define SENT_HZ  0xCCCCCCCCu

static TIM_TypeDef tim;
static Timer_Trigger_t trigger;
static uint16_t psc;
static uint16_t arr;
static uint32_t actual;

void setUp(void) {
    memset(&tim, 0, sizeof tim);
    trigger = (Timer_Trigger_t){0};
    psc = SENT_PSC;
    arr = SENT_ARR;
    actual = SENT_HZ;
}

void tearDown(void) {}

static TIMER_TRIGGER_STATUS calc(const uint32_t clock, const uint32_t rate) {
    return timer_trigger_calc(clock, rate, &psc, &arr, &actual);
}

static void expect_calc(const uint32_t clock, const uint32_t rate,
                        const uint16_t want_psc, const uint16_t want_arr, const uint32_t want_hz) {
    TEST_ASSERT_EQUAL(TIMER_TRIGGER_OK, calc(clock, rate));
    TEST_ASSERT_EQUAL_UINT16(want_psc, psc);
    TEST_ASSERT_EQUAL_UINT16(want_arr, arr);
    TEST_ASSERT_EQUAL_UINT32(want_hz, actual);
}

/* ---- timer_trigger_calc ------------------------------------------------- */

void test_calc_16_khz_from_180_mhz_is_exact_with_no_prescaler(void) {
    expect_calc(CLOCK_HZ, 16000u, 0u, 11249u, 16000u);
}

void test_calc_8_khz_from_180_mhz_is_exact_with_no_prescaler(void) {
    expect_calc(CLOCK_HZ, 8000u, 0u, 22499u, 8000u);
}

void test_calc_a_rate_that_does_not_divide_the_clock_is_rounded_and_reported(void) {
    expect_calc(CLOCK_HZ, 44100u, 0u, 4081u, 44096u);
}

void test_calc_rounds_the_period_to_the_nearest_not_down(void) {
    // 10 / 3 = 3.33 clocks per period -> 3 (ARR 2), and 11 / 3 = 3.67 -> 4 (ARR 3)
    expect_calc(10u, 3u, 0u, 2u, 3u);
    expect_calc(11u, 3u, 0u, 3u, 3u);
}

void test_calc_a_period_that_does_not_fit_16_bits_uses_the_smallest_prescaler(void) {
    expect_calc(CLOCK_HZ, 1u, 2746u, 65525u, 1u);
    expect_calc(CLOCK_HZ, 100u, 27u, 64285u, 100u);
}

void test_calc_the_longest_period_that_fits_needs_no_prescaler(void) {
    // 65536 clocks is the longest with PSC 0 (ARR 65535)
    expect_calc(65536u, 1u, 0u, 65535u, 1u);
}

void test_calc_one_clock_more_than_that_needs_a_prescaler_of_2(void) {
    // 65537 clocks: divider 2, 65537 / 2 = 32768.5 -> 32769 ticks (halves up)
    expect_calc(65537u, 1u, 1u, 32768u, 1u);
}

void test_calc_a_rate_equal_to_the_clock_is_one_clock_per_period(void) {
    expect_calc(CLOCK_HZ, CLOCK_HZ, 0u, 0u, CLOCK_HZ);
}

void test_calc_the_largest_clock_and_the_smallest_rate_do_not_overflow(void) {
    expect_calc(0xFFFFFFFFu, 1u, 65535u, 65535u, 1u);
}

void test_calc_the_largest_clock_at_the_largest_rate_does_not_overflow(void) {
    expect_calc(0xFFFFFFFFu, 0xFFFFFFFFu, 0u, 0u, 0xFFFFFFFFu);
}

void test_calc_the_rate_it_reports_is_within_a_period_of_the_one_asked_for(void) {
    // for every rate in the audio range the error is below half of one clock of the period
    for (uint32_t rate = 1000u; rate <= 48000u; rate += 1000u) {
        TEST_ASSERT_EQUAL(TIMER_TRIGGER_OK, calc(CLOCK_HZ, rate));
        const uint32_t ticks = ((uint32_t)arr + 1u) * ((uint32_t)psc + 1u);
        TEST_ASSERT_UINT32_WITHIN(1u, CLOCK_HZ / ticks, actual);
        TEST_ASSERT_UINT32_WITHIN(rate / 1000u + 1u, rate, actual);
    }
}

void test_calc_refuses_a_rate_of_zero_and_writes_nothing(void) {
    TEST_ASSERT_EQUAL(TIMER_TRIGGER_ERR_RATE, calc(CLOCK_HZ, 0u));
    TEST_ASSERT_EQUAL_UINT16(SENT_PSC, psc);
    TEST_ASSERT_EQUAL_UINT16(SENT_ARR, arr);
    TEST_ASSERT_EQUAL_UINT32(SENT_HZ, actual);
}

void test_calc_refuses_a_clock_of_zero_and_writes_nothing(void) {
    TEST_ASSERT_EQUAL(TIMER_TRIGGER_ERR_RATE, calc(0u, 16000u));
    TEST_ASSERT_EQUAL_UINT16(SENT_PSC, psc);
    TEST_ASSERT_EQUAL_UINT32(SENT_HZ, actual);
}

void test_calc_refuses_a_rate_above_the_clock_and_writes_nothing(void) {
    TEST_ASSERT_EQUAL(TIMER_TRIGGER_ERR_RATE, calc(CLOCK_HZ, CLOCK_HZ + 1u));
    TEST_ASSERT_EQUAL_UINT16(SENT_PSC, psc);
    TEST_ASSERT_EQUAL_UINT16(SENT_ARR, arr);
    TEST_ASSERT_EQUAL_UINT32(SENT_HZ, actual);
}

void test_calc_with_a_null_output_fails_with_null(void) {
    TEST_ASSERT_EQUAL(TIMER_TRIGGER_ERR_NULL, timer_trigger_calc(CLOCK_HZ, 16000u, nullptr, &arr, &actual));
    TEST_ASSERT_EQUAL(TIMER_TRIGGER_ERR_NULL, timer_trigger_calc(CLOCK_HZ, 16000u, &psc, nullptr, &actual));
    TEST_ASSERT_EQUAL(TIMER_TRIGGER_ERR_NULL, timer_trigger_calc(CLOCK_HZ, 16000u, &psc, &arr, nullptr));
}

/* ---- timer_trigger_init, start, stop ------------------------------------ */

void test_init_writes_the_period_and_selects_the_update_event_as_trgo(void) {
    TEST_ASSERT_EQUAL(TIMER_TRIGGER_OK, timer_trigger_init(&trigger, &tim, CLOCK_HZ, 16000u));

    TEST_ASSERT_EQUAL_UINT32(0u, tim.PSC);
    TEST_ASSERT_EQUAL_UINT32(11249u, tim.ARR);
    TEST_ASSERT_EQUAL_HEX32(0x20u, tim.CR2);
}

void test_init_loads_the_registers_at_once_with_an_update_event(void) {
    TEST_ASSERT_EQUAL(TIMER_TRIGGER_OK, timer_trigger_init(&trigger, &tim, CLOCK_HZ, 16000u));

    TEST_ASSERT_EQUAL_HEX32(0x1u, tim.EGR);
}

void test_init_does_not_start_the_timer(void) {
    tim.CR1 = 0x1u;                                    // left running by someone

    TEST_ASSERT_EQUAL(TIMER_TRIGGER_OK, timer_trigger_init(&trigger, &tim, CLOCK_HZ, 16000u));

    TEST_ASSERT_EQUAL_HEX32(0u, tim.CR1);
}

void test_init_replaces_what_the_registers_held(void) {
    tim.CR2 = 0xFFu;
    tim.PSC = 77u;
    tim.ARR = 99u;

    TEST_ASSERT_EQUAL(TIMER_TRIGGER_OK, timer_trigger_init(&trigger, &tim, CLOCK_HZ, 8000u));

    TEST_ASSERT_EQUAL_HEX32(0x20u, tim.CR2);
    TEST_ASSERT_EQUAL_UINT32(0u, tim.PSC);
    TEST_ASSERT_EQUAL_UINT32(22499u, tim.ARR);
}

void test_init_keeps_the_timer_and_the_rate_it_really_has(void) {
    TEST_ASSERT_EQUAL(TIMER_TRIGGER_OK, timer_trigger_init(&trigger, &tim, CLOCK_HZ, 44100u));

    TEST_ASSERT_EQUAL_PTR(&tim, trigger.timer);
    TEST_ASSERT_EQUAL_UINT32(44096u, trigger.rate_hz);
}

void test_init_with_a_rate_that_is_refused_touches_nothing(void) {
    tim.PSC = 5u;
    tim.ARR = 6u;
    tim.CR2 = 0x7u;
    tim.EGR = 0u;

    TEST_ASSERT_EQUAL(TIMER_TRIGGER_ERR_RATE, timer_trigger_init(&trigger, &tim, CLOCK_HZ, 0u));

    TEST_ASSERT_EQUAL_UINT32(5u, tim.PSC);
    TEST_ASSERT_EQUAL_UINT32(6u, tim.ARR);
    TEST_ASSERT_EQUAL_HEX32(0x7u, tim.CR2);
    TEST_ASSERT_EQUAL_HEX32(0u, tim.EGR);
    TEST_ASSERT_NULL(trigger.timer);
}

void test_init_with_null_fails_with_null(void) {
    TEST_ASSERT_EQUAL(TIMER_TRIGGER_ERR_NULL, timer_trigger_init(nullptr, &tim, CLOCK_HZ, 16000u));
    TEST_ASSERT_EQUAL(TIMER_TRIGGER_ERR_NULL, timer_trigger_init(&trigger, nullptr, CLOCK_HZ, 16000u));
}

void test_start_sets_cen_and_keeps_the_other_bits(void) {
    TEST_ASSERT_EQUAL(TIMER_TRIGGER_OK, timer_trigger_init(&trigger, &tim, CLOCK_HZ, 16000u));
    tim.CR1 = 0x80u;

    timer_trigger_start(&trigger);

    TEST_ASSERT_EQUAL_HEX32(0x81u, tim.CR1);
}

void test_stop_clears_cen_and_keeps_the_other_bits(void) {
    TEST_ASSERT_EQUAL(TIMER_TRIGGER_OK, timer_trigger_init(&trigger, &tim, CLOCK_HZ, 16000u));
    tim.CR1 = 0x81u;

    timer_trigger_stop(&trigger);

    TEST_ASSERT_EQUAL_HEX32(0x80u, tim.CR1);
}

void test_start_and_stop_leave_the_period_alone(void) {
    TEST_ASSERT_EQUAL(TIMER_TRIGGER_OK, timer_trigger_init(&trigger, &tim, CLOCK_HZ, 16000u));

    timer_trigger_start(&trigger);
    timer_trigger_stop(&trigger);

    TEST_ASSERT_EQUAL_UINT32(0u, tim.PSC);
    TEST_ASSERT_EQUAL_UINT32(11249u, tim.ARR);
    TEST_ASSERT_EQUAL_HEX32(0x20u, tim.CR2);
}

static void run_calc_tests(void) {
    RUN_TEST(test_calc_16_khz_from_180_mhz_is_exact_with_no_prescaler);
    RUN_TEST(test_calc_8_khz_from_180_mhz_is_exact_with_no_prescaler);
    RUN_TEST(test_calc_a_rate_that_does_not_divide_the_clock_is_rounded_and_reported);
    RUN_TEST(test_calc_rounds_the_period_to_the_nearest_not_down);
    RUN_TEST(test_calc_a_period_that_does_not_fit_16_bits_uses_the_smallest_prescaler);
    RUN_TEST(test_calc_the_longest_period_that_fits_needs_no_prescaler);
    RUN_TEST(test_calc_one_clock_more_than_that_needs_a_prescaler_of_2);
    RUN_TEST(test_calc_a_rate_equal_to_the_clock_is_one_clock_per_period);
    RUN_TEST(test_calc_the_largest_clock_and_the_smallest_rate_do_not_overflow);
    RUN_TEST(test_calc_the_largest_clock_at_the_largest_rate_does_not_overflow);
    RUN_TEST(test_calc_the_rate_it_reports_is_within_a_period_of_the_one_asked_for);
    RUN_TEST(test_calc_refuses_a_rate_of_zero_and_writes_nothing);
    RUN_TEST(test_calc_refuses_a_clock_of_zero_and_writes_nothing);
    RUN_TEST(test_calc_refuses_a_rate_above_the_clock_and_writes_nothing);
    RUN_TEST(test_calc_with_a_null_output_fails_with_null);
}

static void run_init_tests(void) {
    RUN_TEST(test_init_writes_the_period_and_selects_the_update_event_as_trgo);
    RUN_TEST(test_init_loads_the_registers_at_once_with_an_update_event);
    RUN_TEST(test_init_does_not_start_the_timer);
    RUN_TEST(test_init_replaces_what_the_registers_held);
    RUN_TEST(test_init_keeps_the_timer_and_the_rate_it_really_has);
    RUN_TEST(test_init_with_a_rate_that_is_refused_touches_nothing);
    RUN_TEST(test_init_with_null_fails_with_null);
    RUN_TEST(test_start_sets_cen_and_keeps_the_other_bits);
    RUN_TEST(test_stop_clears_cen_and_keeps_the_other_bits);
    RUN_TEST(test_start_and_stop_leave_the_period_alone);
}

int main(void) {
    UNITY_BEGIN();

    run_calc_tests();
    run_init_tests();

    return UNITY_END();
}
