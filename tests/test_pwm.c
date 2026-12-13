#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "stm32f4xx.h"
#include "pwm.h"

#define SENT_PSC 0xAAAAu
#define SENT_ARR 0xBBBBu

static PWM_Timing timing;
static TIM_TypeDef tim;
static Pwm_t pwm;
static const PWM_Config servo_cfg = {.freq_hz = 50u, .tick_hz = 1000000u};

void setUp(void) {
    timing = (PWM_Timing){.psc = SENT_PSC, .arr = SENT_ARR};
    tim = (TIM_TypeDef){0};
    pwm = (Pwm_t){0};
}

void tearDown(void) {}

static PWM_STATUS calc(uint32_t clk, uint32_t tick, uint32_t freq) {
    PWM_Config cfg = {.freq_hz = freq, .tick_hz = tick};
    return pwm_calc_timing(clk, &cfg, &timing);
}

static void expect_error_and_untouched(PWM_STATUS expected, uint32_t clk, uint32_t tick, uint32_t freq) {
    setUp();
    TEST_ASSERT_EQUAL(expected, calc(clk, tick, freq));
    TEST_ASSERT_EQUAL_UINT16(SENT_PSC, timing.psc);
    TEST_ASSERT_EQUAL_UINT16(SENT_ARR, timing.arr);
}

// ---- pwm_timer_clock_hz ----

static void test_timer_clock_doubles_when_apb_is_divided(void) {
    TEST_ASSERT_EQUAL_UINT32(90000000u, pwm_timer_clock_hz(180000000u, 45000000u));   // APB1 /4
    TEST_ASSERT_EQUAL_UINT32(180000000u, pwm_timer_clock_hz(180000000u, 90000000u));  // APB2 /2
    TEST_ASSERT_EQUAL_UINT32(45000000u, pwm_timer_clock_hz(180000000u, 22500000u));   // APB /8
}

static void test_timer_clock_equals_apb_when_not_divided(void) {
    TEST_ASSERT_EQUAL_UINT32(180000000u, pwm_timer_clock_hz(180000000u, 180000000u));
    TEST_ASSERT_EQUAL_UINT32(16000000u, pwm_timer_clock_hz(16000000u, 16000000u));
}

static void test_timer_clock_zero_and_impossible_inputs_give_zero(void) {
    TEST_ASSERT_EQUAL_UINT32(0u, pwm_timer_clock_hz(180000000u, 0u));
    TEST_ASSERT_EQUAL_UINT32(0u, pwm_timer_clock_hz(0u, 0u));
    TEST_ASSERT_EQUAL_UINT32(0u, pwm_timer_clock_hz(45000000u, 180000000u));   // apb above hclk
}

// ---- pwm_calc_timing: results ----

static void test_servo_50hz_from_tim2_at_90mhz(void) {
    TEST_ASSERT_EQUAL(PWM_OK, calc(90000000u, 1000000u, 50u));
    TEST_ASSERT_EQUAL_UINT16(89, timing.psc);
    TEST_ASSERT_EQUAL_UINT16(19999, timing.arr);
}

static void test_servo_50hz_from_tim1_at_180mhz(void) {
    TEST_ASSERT_EQUAL(PWM_OK, calc(180000000u, 1000000u, 50u));
    TEST_ASSERT_EQUAL_UINT16(179, timing.psc);
    TEST_ASSERT_EQUAL_UINT16(19999, timing.arr);
}

static void test_motor_20khz_with_tick_equal_to_timer_clock(void) {
    TEST_ASSERT_EQUAL(PWM_OK, calc(90000000u, 90000000u, 20000u));
    TEST_ASSERT_EQUAL_UINT16(0, timing.psc);
    TEST_ASSERT_EQUAL_UINT16(4499, timing.arr);
}

static void test_psc_at_the_16_bit_limit_is_accepted(void) {
    // 65,536,000 / 1000 = 65536 -> psc 65535
    TEST_ASSERT_EQUAL(PWM_OK, calc(65536000u, 1000u, 10u));
    TEST_ASSERT_EQUAL_UINT16(65535, timing.psc);
    TEST_ASSERT_EQUAL_UINT16(99, timing.arr);
}

static void test_arr_at_the_16_bit_limit_is_accepted(void) {
    // tick 65536, freq 1 -> arr 65535
    TEST_ASSERT_EQUAL(PWM_OK, calc(65536u, 65536u, 1u));
    TEST_ASSERT_EQUAL_UINT16(0, timing.psc);
    TEST_ASSERT_EQUAL_UINT16(65535, timing.arr);
}

static void test_smallest_period_is_two_ticks(void) {
    // 1 MHz tick, 500 kHz -> arr 1
    TEST_ASSERT_EQUAL(PWM_OK, calc(90000000u, 1000000u, 500000u));
    TEST_ASSERT_EQUAL_UINT16(1, timing.arr);
}

static void test_non_integer_period_is_truncated(void) {
    // 1 MHz / 300 Hz = 3333.33 -> arr 3332, the actual frequency is a little above 300 Hz
    TEST_ASSERT_EQUAL(PWM_OK, calc(90000000u, 1000000u, 300u));
    TEST_ASSERT_EQUAL_UINT16(3332, timing.arr);
}

// ---- pwm_calc_timing: each error, with the output left untouched ----

static void test_null_arguments(void) {
    PWM_Config cfg = {.freq_hz = 50u, .tick_hz = 1000000u};

    TEST_ASSERT_EQUAL(PWM_ERR_NULL, pwm_calc_timing(90000000u, nullptr, &timing));
    TEST_ASSERT_EQUAL(PWM_ERR_NULL, pwm_calc_timing(90000000u, &cfg, nullptr));
    TEST_ASSERT_EQUAL_UINT16(SENT_PSC, timing.psc);
}

static void test_clock_zero(void) {
    expect_error_and_untouched(PWM_ERR_CLOCK_ZERO, 0u, 1000000u, 50u);
}

static void test_tick_zero(void) {
    expect_error_and_untouched(PWM_ERR_TICK_ZERO, 90000000u, 0u, 50u);
}

static void test_freq_zero(void) {
    expect_error_and_untouched(PWM_ERR_FREQ_ZERO, 90000000u, 1000000u, 0u);
}

static void test_tick_must_divide_the_timer_clock(void) {
    expect_error_and_untouched(PWM_ERR_TICK_NOT_DIVISOR, 90000000u, 7u, 1u);
    expect_error_and_untouched(PWM_ERR_TICK_NOT_DIVISOR, 1000u, 2000u, 1u);      // tick above the clock
}

static void test_psc_overflow_one_past_the_limit(void) {
    // 65,537,000 / 1000 = 65537 -> psc 65536
    expect_error_and_untouched(PWM_ERR_PSC_OVERFLOW, 65537000u, 1000u, 10u);
}

static void test_arr_overflow_one_past_the_limit(void) {
    // tick 65537, freq 1 -> arr 65536
    expect_error_and_untouched(PWM_ERR_ARR_OVERFLOW, 65537u, 65537u, 1u);
}

static void test_freq_too_high_boundaries(void) {
    expect_error_and_untouched(PWM_ERR_FREQ_TOO_HIGH, 90000000u, 1000000u, 600000u);    // 1 tick per period
    expect_error_and_untouched(PWM_ERR_FREQ_TOO_HIGH, 90000000u, 1000000u, 1000000u);
    expect_error_and_untouched(PWM_ERR_FREQ_TOO_HIGH, 90000000u, 1000000u, 2000000u);   // above the tick rate
}

// ---- precedence: two faults at once, the earlier rule wins ----

static void test_null_beats_everything(void) {
    TEST_ASSERT_EQUAL(PWM_ERR_NULL, pwm_calc_timing(0u, nullptr, nullptr));
}

static void test_clock_zero_beats_tick_zero_and_freq_zero(void) {
    expect_error_and_untouched(PWM_ERR_CLOCK_ZERO, 0u, 0u, 0u);
}

static void test_tick_zero_beats_freq_zero(void) {
    expect_error_and_untouched(PWM_ERR_TICK_ZERO, 90000000u, 0u, 0u);
}

static void test_freq_zero_beats_not_divisor(void) {
    expect_error_and_untouched(PWM_ERR_FREQ_ZERO, 90000000u, 7u, 0u);
}

static void test_not_divisor_beats_psc_overflow(void) {
    expect_error_and_untouched(PWM_ERR_TICK_NOT_DIVISOR, 65537500u, 1000u, 10u);
}

static void test_psc_overflow_beats_freq_too_high(void) {
    expect_error_and_untouched(PWM_ERR_PSC_OVERFLOW, 65537000u, 1000u, 2000u);
}

// ---- pwm_init ----

static PWM_STATUS init_servo(uint8_t channel) {
    return pwm_init(&pwm, &tim, channel, &servo_cfg, 90000000u);
}

static void test_init_ok_fills_the_handle(void) {
    TEST_ASSERT_EQUAL(PWM_OK, init_servo(1));
    TEST_ASSERT_EQUAL_PTR(&tim, pwm.inner);
    TEST_ASSERT_EQUAL_UINT8(1, pwm.channel);
}

static void test_init_writes_prescaler_and_reload(void) {
    (void)init_servo(1);

    TEST_ASSERT_EQUAL_UINT32(89u, tim.PSC);
    TEST_ASSERT_EQUAL_UINT32(19999u, tim.ARR);
}

static void test_init_sets_pwm_mode1_with_preload_per_channel(void) {
    const uint32_t ccmr1[4] = {0x0068u, 0x6800u, 0u, 0u};
    const uint32_t ccmr2[4] = {0u, 0u, 0x0068u, 0x6800u};

    for (uint8_t ch = 1; ch <= 4; ch++) {
        setUp();
        TEST_ASSERT_EQUAL(PWM_OK, init_servo(ch));
        TEST_ASSERT_EQUAL_HEX32(ccmr1[ch - 1], tim.CCMR1);
        TEST_ASSERT_EQUAL_HEX32(ccmr2[ch - 1], tim.CCMR2);
    }
}

static void test_init_enables_the_channel_output_bit(void) {
    const uint32_t expected[4] = {0x0001u, 0x0010u, 0x0100u, 0x1000u};

    for (uint8_t ch = 1; ch <= 4; ch++) {
        setUp();
        (void)init_servo(ch);
        TEST_ASSERT_EQUAL_HEX32(expected[ch - 1], tim.CCER);
    }
}

static void test_init_enables_auto_reload_preload_then_starts_the_counter(void) {
    (void)init_servo(1);

    TEST_ASSERT_EQUAL_HEX32(0x0081u, tim.CR1);      // ARPE (bit 7) | CEN (bit 0)
    TEST_ASSERT_BITS_HIGH(1u, tim.EGR);             // UG requested so PSC/ARR load now
}

static void test_init_starts_with_a_zero_pulse_on_its_own_channel_only(void) {
    tim.CCR1 = 11; tim.CCR2 = 22; tim.CCR3 = 33; tim.CCR4 = 44;

    (void)init_servo(2);

    TEST_ASSERT_EQUAL_UINT32(11, tim.CCR1);
    TEST_ASSERT_EQUAL_UINT32(0, tim.CCR2);
    TEST_ASSERT_EQUAL_UINT32(33, tim.CCR3);
    TEST_ASSERT_EQUAL_UINT32(44, tim.CCR4);
}

static void test_init_keeps_the_other_channel_in_the_same_ccmr(void) {
    tim.CCMR1 = 0x6800u;           // channel 2 already configured

    (void)init_servo(1);

    TEST_ASSERT_EQUAL_HEX32(0x6868u, tim.CCMR1);
}

static void test_init_replaces_stale_bits_of_its_own_channel_field(void) {
    tim.CCMR1 = 0xFFFFu;

    (void)init_servo(1);
    TEST_ASSERT_EQUAL_HEX32(0xFF68u, tim.CCMR1);       // low byte replaced, high byte kept

    setUp();
    tim.CCMR1 = 0xFFFFu;
    (void)init_servo(2);
    TEST_ASSERT_EQUAL_HEX32(0x68FFu, tim.CCMR1);       // high byte replaced, low byte kept
}

static void test_init_keeps_other_ccer_and_cr1_bits(void) {
    tim.CCER = 0x1000u;            // channel 4 already on
    tim.CR1 = 0x0008u;             // one-pulse mode bit

    (void)init_servo(1);

    TEST_ASSERT_EQUAL_HEX32(0x1001u, tim.CCER);
    TEST_ASSERT_EQUAL_HEX32(0x0089u, tim.CR1);
}

static void test_init_failure_leaves_the_timer_and_handle_untouched(void) {
    const TIM_TypeDef zero = {0};
    Pwm_t sentinel = {.inner = (TIM_TypeDef *)0x1234, .channel = 9};

    pwm = sentinel;
    TEST_ASSERT_EQUAL(PWM_ERR_CHANNEL, init_servo(0));
    TEST_ASSERT_EQUAL_MEMORY(&zero, &tim, sizeof tim);

    TEST_ASSERT_EQUAL(PWM_ERR_CHANNEL, init_servo(5));
    TEST_ASSERT_EQUAL_MEMORY(&zero, &tim, sizeof tim);

    PWM_Config bad = {.freq_hz = 50u, .tick_hz = 0u};
    TEST_ASSERT_EQUAL(PWM_ERR_TICK_ZERO, pwm_init(&pwm, &tim, 1, &bad, 90000000u));
    TEST_ASSERT_EQUAL_MEMORY(&zero, &tim, sizeof tim);

    TEST_ASSERT_EQUAL_PTR(sentinel.inner, pwm.inner);
    TEST_ASSERT_EQUAL_UINT8(9, pwm.channel);
}

static void test_init_null_arguments(void) {
    const TIM_TypeDef zero = {0};

    TEST_ASSERT_EQUAL(PWM_ERR_NULL, pwm_init(nullptr, &tim, 1, &servo_cfg, 90000000u));
    TEST_ASSERT_EQUAL(PWM_ERR_NULL, pwm_init(&pwm, nullptr, 1, &servo_cfg, 90000000u));
    TEST_ASSERT_EQUAL(PWM_ERR_NULL, pwm_init(&pwm, &tim, 1, nullptr, 90000000u));
    TEST_ASSERT_EQUAL_MEMORY(&zero, &tim, sizeof tim);
}

// ---- pwm_set_pulse_ticks ----

static void test_set_pulse_writes_the_right_ccr_for_each_channel(void) {
    for (uint8_t ch = 1; ch <= 4; ch++) {
        setUp();
        tim.CCR1 = 101; tim.CCR2 = 102; tim.CCR3 = 103; tim.CCR4 = 104;
        TEST_ASSERT_EQUAL(PWM_OK, init_servo(ch));
        tim.CCR1 = 101; tim.CCR2 = 102; tim.CCR3 = 103; tim.CCR4 = 104;

        TEST_ASSERT_EQUAL(PWM_OK, pwm_set_pulse_ticks(&pwm, 1500u));

        TEST_ASSERT_EQUAL_UINT32(ch == 1 ? 1500u : 101u, tim.CCR1);
        TEST_ASSERT_EQUAL_UINT32(ch == 2 ? 1500u : 102u, tim.CCR2);
        TEST_ASSERT_EQUAL_UINT32(ch == 3 ? 1500u : 103u, tim.CCR3);
        TEST_ASSERT_EQUAL_UINT32(ch == 4 ? 1500u : 104u, tim.CCR4);
    }
}

static void test_set_pulse_accepts_zero_and_the_full_period(void) {
    (void)init_servo(1);

    TEST_ASSERT_EQUAL(PWM_OK, pwm_set_pulse_ticks(&pwm, 0u));
    TEST_ASSERT_EQUAL_UINT32(0u, tim.CCR1);

    TEST_ASSERT_EQUAL(PWM_OK, pwm_set_pulse_ticks(&pwm, 20000u));      // ARR + 1 = 100 % duty
    TEST_ASSERT_EQUAL_UINT32(20000u, tim.CCR1);
}

static void test_set_pulse_one_past_the_period_is_rejected_and_ccr_kept(void) {
    (void)init_servo(1);
    TEST_ASSERT_EQUAL(PWM_OK, pwm_set_pulse_ticks(&pwm, 1500u));

    TEST_ASSERT_EQUAL(PWM_ERR_PULSE_RANGE, pwm_set_pulse_ticks(&pwm, 20001u));
    TEST_ASSERT_EQUAL_UINT32(1500u, tim.CCR1);
}

static void test_set_pulse_limit_follows_the_timer_arr_register(void) {
    (void)init_servo(1);
    tim.ARR = 999u;

    TEST_ASSERT_EQUAL(PWM_OK, pwm_set_pulse_ticks(&pwm, 1000u));
    TEST_ASSERT_EQUAL(PWM_ERR_PULSE_RANGE, pwm_set_pulse_ticks(&pwm, 1001u));
}

static void test_set_pulse_null_and_unbound_handles(void) {
    Pwm_t unbound = {0};

    TEST_ASSERT_EQUAL(PWM_ERR_NULL, pwm_set_pulse_ticks(nullptr, 1500u));
    TEST_ASSERT_EQUAL(PWM_ERR_NULL, pwm_set_pulse_ticks(&unbound, 1500u));
}

static void test_set_pulse_invalid_channel_in_the_handle_is_an_error_not_a_crash(void) {
    (void)init_servo(1);
    pwm.channel = 7;

    TEST_ASSERT_EQUAL(PWM_ERR_CHANNEL, pwm_set_pulse_ticks(&pwm, 1500u));
    TEST_ASSERT_EQUAL_UINT32(0u, tim.CCR1);
}

// ---- the ready-made servo config macro ----

static void test_servo_macro_is_50hz_with_a_1mhz_tick(void) {
    PWM_Config cfg = PWM_CONFIG_SERVO_50_HZ;

    TEST_ASSERT_EQUAL_UINT32(50u, cfg.freq_hz);
    TEST_ASSERT_EQUAL_UINT32(1000000u, cfg.tick_hz);
}

static void test_servo_macro_gives_valid_timing_on_tim2(void) {
    PWM_Config cfg = PWM_CONFIG_SERVO_50_HZ;

    TEST_ASSERT_EQUAL(PWM_OK, pwm_calc_timing(90000000u, &cfg, &timing));
    TEST_ASSERT_EQUAL_UINT16(89, timing.psc);
    TEST_ASSERT_EQUAL_UINT16(19999, timing.arr);
}

int main(void) {
    UNITY_BEGIN();

    RUN_TEST(test_timer_clock_doubles_when_apb_is_divided);
    RUN_TEST(test_timer_clock_equals_apb_when_not_divided);
    RUN_TEST(test_timer_clock_zero_and_impossible_inputs_give_zero);

    RUN_TEST(test_servo_50hz_from_tim2_at_90mhz);
    RUN_TEST(test_servo_50hz_from_tim1_at_180mhz);
    RUN_TEST(test_motor_20khz_with_tick_equal_to_timer_clock);
    RUN_TEST(test_psc_at_the_16_bit_limit_is_accepted);
    RUN_TEST(test_arr_at_the_16_bit_limit_is_accepted);
    RUN_TEST(test_smallest_period_is_two_ticks);
    RUN_TEST(test_non_integer_period_is_truncated);

    RUN_TEST(test_null_arguments);
    RUN_TEST(test_clock_zero);
    RUN_TEST(test_tick_zero);
    RUN_TEST(test_freq_zero);
    RUN_TEST(test_tick_must_divide_the_timer_clock);
    RUN_TEST(test_psc_overflow_one_past_the_limit);
    RUN_TEST(test_arr_overflow_one_past_the_limit);
    RUN_TEST(test_freq_too_high_boundaries);

    RUN_TEST(test_null_beats_everything);
    RUN_TEST(test_clock_zero_beats_tick_zero_and_freq_zero);
    RUN_TEST(test_tick_zero_beats_freq_zero);
    RUN_TEST(test_freq_zero_beats_not_divisor);
    RUN_TEST(test_not_divisor_beats_psc_overflow);
    RUN_TEST(test_psc_overflow_beats_freq_too_high);

    RUN_TEST(test_init_ok_fills_the_handle);
    RUN_TEST(test_init_writes_prescaler_and_reload);
    RUN_TEST(test_init_sets_pwm_mode1_with_preload_per_channel);
    RUN_TEST(test_init_enables_the_channel_output_bit);
    RUN_TEST(test_init_enables_auto_reload_preload_then_starts_the_counter);
    RUN_TEST(test_init_starts_with_a_zero_pulse_on_its_own_channel_only);
    RUN_TEST(test_init_keeps_the_other_channel_in_the_same_ccmr);
    RUN_TEST(test_init_replaces_stale_bits_of_its_own_channel_field);
    RUN_TEST(test_init_keeps_other_ccer_and_cr1_bits);
    RUN_TEST(test_init_failure_leaves_the_timer_and_handle_untouched);
    RUN_TEST(test_init_null_arguments);
    RUN_TEST(test_set_pulse_writes_the_right_ccr_for_each_channel);
    RUN_TEST(test_set_pulse_accepts_zero_and_the_full_period);
    RUN_TEST(test_set_pulse_one_past_the_period_is_rejected_and_ccr_kept);
    RUN_TEST(test_set_pulse_limit_follows_the_timer_arr_register);
    RUN_TEST(test_set_pulse_null_and_unbound_handles);
    RUN_TEST(test_set_pulse_invalid_channel_in_the_handle_is_an_error_not_a_crash);

    RUN_TEST(test_servo_macro_is_50hz_with_a_1mhz_tick);
    RUN_TEST(test_servo_macro_gives_valid_timing_on_tim2);

    return UNITY_END();
}
