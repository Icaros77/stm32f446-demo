#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "stm32f4xx.h"
#include "servo.h"

// ---- fake pwm: pwm.c is NOT linked, this replaces pwm_set_pulse_ticks ---------------------

static int n_pwm_calls;
static const Pwm_t *last_pwm;
static uint32_t last_ticks;
static PWM_STATUS pwm_result;

PWM_STATUS pwm_set_pulse_ticks(const Pwm_t *pwm, uint32_t ticks) {
    n_pwm_calls++;
    last_pwm = pwm;
    last_ticks = ticks;
    return pwm_result;
}

static TIM_TypeDef tim;
static Pwm_t pwm;
static Servo_t servo;

// a typical hobby servo: 0..180 degrees over 600..2400 us
static const Servo_Config cfg_180 = {.min_us = 600, .max_us = 2400, .min_deg = 0, .max_deg = 180};

void setUp(void) {
    n_pwm_calls = 0;
    last_pwm = nullptr;
    last_ticks = 0;
    pwm_result = PWM_OK;
    tim = (TIM_TypeDef){0};
    pwm = (Pwm_t){.inner = &tim, .channel = 1};
    servo = (Servo_t){0};
}

void tearDown(void) {}

static void init_with(const Servo_Config *cfg) {
    TEST_ASSERT_EQUAL(SERVO_OK, servo_init(&pwm, cfg, &servo));
    n_pwm_calls = 0;
}

static void expect_pulse(int16_t angle, uint32_t expected_us) {
    n_pwm_calls = 0;
    TEST_ASSERT_EQUAL(SERVO_OK, servo_set_angle(&servo, angle));
    TEST_ASSERT_EQUAL_INT(1, n_pwm_calls);
    TEST_ASSERT_EQUAL_UINT32(expected_us, last_ticks);
}

// ---- servo_init ---------------------------------------------------------------------------

static void test_init_ok_keeps_the_pwm_and_a_copy_of_the_config(void) {
    TEST_ASSERT_EQUAL(SERVO_OK, servo_init(&pwm, &cfg_180, &servo));

    TEST_ASSERT_EQUAL_PTR(&pwm, servo.pwm);
    TEST_ASSERT_EQUAL_UINT16(600, servo.config.min_us);
    TEST_ASSERT_EQUAL_UINT16(2400, servo.config.max_us);
    TEST_ASSERT_EQUAL_INT16(0, servo.config.min_deg);
    TEST_ASSERT_EQUAL_INT16(180, servo.config.max_deg);
}

static void test_init_copies_the_config_it_does_not_point_at_it(void) {
    Servo_Config local = cfg_180;
    TEST_ASSERT_EQUAL(SERVO_OK, servo_init(&pwm, &local, &servo));

    local.max_us = 1;
    local.max_deg = 1;

    TEST_ASSERT_EQUAL_UINT16(2400, servo.config.max_us);
    TEST_ASSERT_EQUAL_INT16(180, servo.config.max_deg);
}

static void test_init_does_not_move_the_servo(void) {
    (void)servo_init(&pwm, &cfg_180, &servo);

    TEST_ASSERT_EQUAL_INT(0, n_pwm_calls);
}

static void test_init_null_arguments(void) {
    TEST_ASSERT_EQUAL(SERVO_ERR_NULL, servo_init(nullptr, &cfg_180, &servo));
    TEST_ASSERT_EQUAL(SERVO_ERR_NULL, servo_init(&pwm, nullptr, &servo));
    TEST_ASSERT_EQUAL(SERVO_ERR_NULL, servo_init(&pwm, &cfg_180, nullptr));
}

static void test_init_unbound_pwm_handle_is_rejected(void) {
    Pwm_t unbound = {0};

    TEST_ASSERT_EQUAL(SERVO_ERR_NULL, servo_init(&unbound, &cfg_180, &servo));
    TEST_ASSERT_NULL(servo.pwm);
}

static void test_init_rejects_an_empty_or_reversed_pulse_range(void) {
    Servo_Config equal = cfg_180;
    equal.max_us = equal.min_us;
    Servo_Config reversed = cfg_180;
    reversed.max_us = 500;

    TEST_ASSERT_EQUAL(SERVO_ERR_CONFIG, servo_init(&pwm, &equal, &servo));
    TEST_ASSERT_EQUAL(SERVO_ERR_CONFIG, servo_init(&pwm, &reversed, &servo));
}

static void test_init_rejects_an_empty_or_reversed_angle_range(void) {
    Servo_Config equal = cfg_180;
    equal.max_deg = equal.min_deg;                    // would divide by zero
    Servo_Config reversed = cfg_180;
    reversed.max_deg = -10;

    TEST_ASSERT_EQUAL(SERVO_ERR_CONFIG, servo_init(&pwm, &equal, &servo));
    TEST_ASSERT_EQUAL(SERVO_ERR_CONFIG, servo_init(&pwm, &reversed, &servo));
}

static void test_init_failure_leaves_the_output_untouched(void) {
    Servo_Config bad = cfg_180;
    bad.max_deg = bad.min_deg;
    servo.pwm = (Pwm_t *)0x1234;
    servo.config.min_us = 77;

    TEST_ASSERT_EQUAL(SERVO_ERR_CONFIG, servo_init(&pwm, &bad, &servo));

    TEST_ASSERT_EQUAL_PTR(0x1234, servo.pwm);
    TEST_ASSERT_EQUAL_UINT16(77, servo.config.min_us);
}

static void test_init_null_beats_bad_config(void) {
    Servo_Config bad = {0};

    TEST_ASSERT_EQUAL(SERVO_ERR_NULL, servo_init(nullptr, &bad, &servo));
}

// ---- servo_set_angle: the mapping ----------------------------------------------------------

static void test_angle_maps_the_ends_and_the_middle(void) {
    init_with(&cfg_180);

    expect_pulse(0, 600);
    expect_pulse(90, 1500);
    expect_pulse(180, 2400);
}

static void test_angle_is_linear_in_between(void) {
    init_with(&cfg_180);

    expect_pulse(1, 610);
    expect_pulse(45, 1050);
    expect_pulse(135, 1950);
}

static void test_angle_goes_to_the_pwm_handle_it_was_given(void) {
    init_with(&cfg_180);

    TEST_ASSERT_EQUAL(SERVO_OK, servo_set_angle(&servo, 90));

    TEST_ASSERT_EQUAL_PTR(&pwm, last_pwm);
}

static void test_angle_with_negative_degrees_and_a_narrow_pulse_range(void) {
    const Servo_Config cfg = {.min_us = 1000, .max_us = 2000, .min_deg = -90, .max_deg = 90};
    init_with(&cfg);

    expect_pulse(-90, 1000);
    expect_pulse(0, 1500);
    expect_pulse(90, 2000);
    expect_pulse(45, 1750);
    expect_pulse(-45, 1250);
}

static void test_angle_truncates_when_the_scale_is_not_whole(void) {
    const Servo_Config cfg = {.min_us = 1000, .max_us = 2000, .min_deg = 0, .max_deg = 180};
    init_with(&cfg);

    expect_pulse(1, 1005);       // 5.55 us per degree -> 5
    expect_pulse(179, 1994);     // 994.4 -> 994
}

// ---- servo_set_angle: clamping --------------------------------------------------------------

static void test_angle_below_the_minimum_is_clamped(void) {
    init_with(&cfg_180);

    expect_pulse(-1, 600);
    expect_pulse(-500, 600);
    expect_pulse(INT16_MIN, 600);
}

static void test_angle_above_the_maximum_is_clamped(void) {
    init_with(&cfg_180);

    expect_pulse(181, 2400);
    expect_pulse(500, 2400);
    expect_pulse(INT16_MAX, 2400);
}

static void test_clamping_respects_a_config_with_negative_limits(void) {
    const Servo_Config cfg = {.min_us = 1000, .max_us = 2000, .min_deg = -90, .max_deg = 90};
    init_with(&cfg);

    expect_pulse(-91, 1000);
    expect_pulse(91, 2000);
}

static void test_the_pulse_never_leaves_the_configured_range(void) {
    init_with(&cfg_180);

    for (int32_t a = -300; a <= 500; a += 7) {
        n_pwm_calls = 0;
        TEST_ASSERT_EQUAL(SERVO_OK, servo_set_angle(&servo, (int16_t)a));
        TEST_ASSERT_TRUE(last_ticks >= 600u && last_ticks <= 2400u);
    }
}

// ---- servo_set_angle: arithmetic range ------------------------------------------------------

static void test_the_widest_possible_config_does_not_overflow(void) {
    // (32767 - -32768) * (65535 - 0) = 4,294,836,225: too big for a signed 32-bit product
    const Servo_Config cfg = {.min_us = 0, .max_us = 65535, .min_deg = INT16_MIN, .max_deg = INT16_MAX};
    init_with(&cfg);

    expect_pulse(INT16_MAX, 65535);
    expect_pulse(INT16_MIN, 0);
}

static void test_a_large_but_realistic_span_is_exact(void) {
    const Servo_Config cfg = {.min_us = 500, .max_us = 2500, .min_deg = 0, .max_deg = 270};
    init_with(&cfg);

    expect_pulse(135, 1500);
    expect_pulse(270, 2500);
}

// ---- servo_set_angle: errors ----------------------------------------------------------------

static void test_set_angle_null_and_uninitialised_servo(void) {
    Servo_t blank = {0};

    TEST_ASSERT_EQUAL(SERVO_ERR_NULL, servo_set_angle(nullptr, 90));
    TEST_ASSERT_EQUAL(SERVO_ERR_NULL, servo_set_angle(&blank, 90));
    TEST_ASSERT_EQUAL_INT(0, n_pwm_calls);
}

static void test_a_pwm_failure_is_reported_as_a_servo_pwm_error(void) {
    init_with(&cfg_180);
    pwm_result = PWM_ERR_PULSE_RANGE;

    TEST_ASSERT_EQUAL(SERVO_ERR_PWM, servo_set_angle(&servo, 90));
    TEST_ASSERT_EQUAL_INT(1, n_pwm_calls);
}

static void test_each_call_sends_exactly_one_pwm_update(void) {
    init_with(&cfg_180);

    (void)servo_set_angle(&servo, 10);
    (void)servo_set_angle(&servo, 20);

    TEST_ASSERT_EQUAL_INT(2, n_pwm_calls);
    TEST_ASSERT_EQUAL_UINT32(800, last_ticks);
}

int main(void) {
    UNITY_BEGIN();

    RUN_TEST(test_init_ok_keeps_the_pwm_and_a_copy_of_the_config);
    RUN_TEST(test_init_copies_the_config_it_does_not_point_at_it);
    RUN_TEST(test_init_does_not_move_the_servo);
    RUN_TEST(test_init_null_arguments);
    RUN_TEST(test_init_unbound_pwm_handle_is_rejected);
    RUN_TEST(test_init_rejects_an_empty_or_reversed_pulse_range);
    RUN_TEST(test_init_rejects_an_empty_or_reversed_angle_range);
    RUN_TEST(test_init_failure_leaves_the_output_untouched);
    RUN_TEST(test_init_null_beats_bad_config);

    RUN_TEST(test_angle_maps_the_ends_and_the_middle);
    RUN_TEST(test_angle_is_linear_in_between);
    RUN_TEST(test_angle_goes_to_the_pwm_handle_it_was_given);
    RUN_TEST(test_angle_with_negative_degrees_and_a_narrow_pulse_range);
    RUN_TEST(test_angle_truncates_when_the_scale_is_not_whole);

    RUN_TEST(test_angle_below_the_minimum_is_clamped);
    RUN_TEST(test_angle_above_the_maximum_is_clamped);
    RUN_TEST(test_clamping_respects_a_config_with_negative_limits);
    RUN_TEST(test_the_pulse_never_leaves_the_configured_range);

    RUN_TEST(test_the_widest_possible_config_does_not_overflow);
    RUN_TEST(test_a_large_but_realistic_span_is_exact);

    RUN_TEST(test_set_angle_null_and_uninitialised_servo);
    RUN_TEST(test_a_pwm_failure_is_reported_as_a_servo_pwm_error);
    RUN_TEST(test_each_call_sends_exactly_one_pwm_update);

    return UNITY_END();
}
