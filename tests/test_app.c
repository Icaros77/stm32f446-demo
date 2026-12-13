#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "stm32f4xx.h"
#include "app.h"

// The app gets its handles from main, so it runs here against fakes it is simply handed:
//   - the MPU6050 on a scripted I2C (--wrap on i2c_read_regs / i2c_write_reg)
//   - the servo on a fake timer, whose CCR1 shows the angle: 600 us + 10 us per degree
//   - the serial port on a fake USART, with the real serial layer on top: what the app
//     sends is read back out of the transmit ring, what it receives goes in through serial_irq

#define ARR_20MS 19999u             // a 20 ms period at 1 MHz ticks
#define CCR_FOR(deg) (600u + 10u * (uint32_t)(deg))

#define SR_RXNE 0x20u

static I2C_TypeDef i2c_regs;
static I2c_t bus;
static TIM_TypeDef tim_regs;
static Pwm_t pwm;
static USART_TypeDef usart_regs;
static Uart_t uart;
static uint8_t rx_store[256];
static uint8_t tx_store[256];
static Serial_t serial;
static App_t app;

// ---- scripted I2C for the MPU-6050 (--wrap on i2c_read_regs / i2c_write_reg) ----

static int n_i2c_calls;
static int i2c_fail_at;             // the call with this index fails, -1 for never
static uint8_t mpu_whoami;
static uint8_t mpu_accel_bytes[6];

I2C_STATUS __wrap_i2c_write_reg(I2c_t *b, uint8_t addr, uint8_t reg, const uint8_t *data, size_t len) {
    (void)b; (void)addr; (void)reg; (void)data; (void)len;
    return n_i2c_calls++ == i2c_fail_at ? I2C_ERR_NACK : I2C_OK;
}

I2C_STATUS __wrap_i2c_read_regs(I2c_t *b, uint8_t addr, uint8_t reg, uint8_t *buf, size_t len) {
    (void)b; (void)addr;
    if (n_i2c_calls++ == i2c_fail_at) {
        return I2C_ERR_NACK;
    }
    if (reg == 0x75 && len == 1) {
        buf[0] = mpu_whoami;
    } else if (reg == 0x3B && len == 6) {
        memcpy(buf, mpu_accel_bytes, 6);
    }
    return I2C_OK;
}

void setUp(void) {
    i2c_regs = (I2C_TypeDef){0};
    bus = (I2c_t){.inner = &i2c_regs};
    n_i2c_calls = 0;
    i2c_fail_at = -1;
    mpu_whoami = 0x68;
    memset(mpu_accel_bytes, 0, sizeof mpu_accel_bytes);

    tim_regs = (TIM_TypeDef){0};
    tim_regs.ARR = ARR_20MS;
    pwm = (Pwm_t){.inner = &tim_regs, .channel = 1u};

    usart_regs = (USART_TypeDef){0};
    uart = (Uart_t){.regs = &usart_regs};
    TEST_ASSERT_EQUAL(SERIAL_OK, serial_init(&serial, &uart, rx_store, sizeof rx_store, tx_store, sizeof tx_store).status);

    app = (App_t){0};
}

void tearDown(void) {}

// accelerometer registers: x, y, z as big endian 16 bit values, 16384 LSB per g
static void set_accel_x_raw(const int16_t raw) {
    mpu_accel_bytes[0] = (uint8_t)((uint16_t)raw >> 8);
    mpu_accel_bytes[1] = (uint8_t)((uint16_t)raw & 0xFFu);
}

static void start_app(void) {
    TEST_ASSERT_EQUAL(APP_OK, app_init(&app, &bus, &pwm, &serial));
    n_i2c_calls = 0;
}

// everything the app has queued for sending, as text
static char sent[128];

static size_t take_sent(void) {
    size_t n = 0u;
    uint8_t byte;

    while (n < sizeof sent - 1u && ring_buffer_pop(&serial.tx, &byte)) {
        sent[n++] = (char)byte;
    }
    sent[n] = '\0';

    return n;
}

static void byte_arrives(const uint8_t byte) {
    usart_regs.SR = SR_RXNE;
    usart_regs.DR = byte;
    serial_irq(&serial);
}

// ---- app_init ----

static void test_init_brings_up_the_mpu6050_and_puts_the_servo_in_the_middle(void) {
    TEST_ASSERT_EQUAL(APP_OK, app_init(&app, &bus, &pwm, &serial));

    TEST_ASSERT_EQUAL_PTR(&bus, app.mpu6050.bus);
    TEST_ASSERT_EQUAL_PTR(&serial, app.serial);
    TEST_ASSERT_EQUAL_UINT32(CCR_FOR(90), tim_regs.CCR1);
    TEST_ASSERT_EQUAL_INT16(90, app.last_angle);
    TEST_ASSERT_EQUAL_UINT32(0u, app.last_read_ms);
    TEST_ASSERT_EQUAL_UINT32(0u, app.tx_dropped);
}

static void test_init_with_null_arguments_touches_nothing(void) {
    TEST_ASSERT_EQUAL(APP_ERR_NULL, app_init(nullptr, &bus, &pwm, &serial));
    TEST_ASSERT_EQUAL(APP_ERR_NULL, app_init(&app, nullptr, &pwm, &serial));
    TEST_ASSERT_EQUAL(APP_ERR_NULL, app_init(&app, &bus, nullptr, &serial));
    TEST_ASSERT_EQUAL(APP_ERR_NULL, app_init(&app, &bus, &pwm, nullptr));

    TEST_ASSERT_EQUAL_INT(0, n_i2c_calls);
    TEST_ASSERT_EQUAL_UINT32(0u, tim_regs.CCR1);
}

static void test_init_with_the_wrong_chip_is_an_mpu6050_failure_and_leaves_the_servo_alone(void) {
    mpu_whoami = 0x70;

    TEST_ASSERT_EQUAL(APP_ERR_MPU6050, app_init(&app, &bus, &pwm, &serial));
    TEST_ASSERT_EQUAL_UINT32(0u, tim_regs.CCR1);
}

static void test_init_with_an_i2c_failure_is_an_mpu6050_failure(void) {
    i2c_fail_at = 1;

    TEST_ASSERT_EQUAL(APP_ERR_MPU6050, app_init(&app, &bus, &pwm, &serial));
}

static void test_init_with_a_pwm_that_has_no_timer_is_a_servo_failure(void) {
    Pwm_t no_timer = {0};

    TEST_ASSERT_EQUAL(APP_ERR_SERVO, app_init(&app, &bus, &no_timer, &serial));
}

static void test_init_with_a_period_too_short_for_the_start_angle_is_a_servo_failure(void) {
    tim_regs.ARR = 100u;                     // a 1500 us pulse does not fit in 100 us

    TEST_ASSERT_EQUAL(APP_ERR_SERVO, app_init(&app, &bus, &pwm, &serial));
}

// ---- app_step: the 50 ms rhythm ----

static void test_step_reads_nothing_before_the_period_is_over(void) {
    start_app();

    TEST_ASSERT_FALSE(app_step(&app, 0u));
    TEST_ASSERT_FALSE(app_step(&app, 49u));

    TEST_ASSERT_EQUAL_INT(0, n_i2c_calls);
    TEST_ASSERT_EQUAL_UINT32(0u, ring_buffer_count(&serial.tx));
}

static void test_step_reads_and_reports_once_per_period(void) {
    start_app();

    (void)app_step(&app, 50u);
    TEST_ASSERT_EQUAL_INT(1, n_i2c_calls);
    TEST_ASSERT_EQUAL_UINT32(50u, app.last_read_ms);
    TEST_ASSERT_TRUE(take_sent() > 0u);

    (void)app_step(&app, 99u);
    TEST_ASSERT_EQUAL_INT(1, n_i2c_calls);                  // not yet

    (void)app_step(&app, 100u);
    TEST_ASSERT_EQUAL_INT(2, n_i2c_calls);
    TEST_ASSERT_EQUAL_UINT32(100u, app.last_read_ms);
}

static void test_step_keeps_the_rhythm_across_the_wrap_of_the_millisecond_counter(void) {
    start_app();
    app.last_read_ms = 0xFFFFFFF0u;

    (void)app_step(&app, 0x00000020u);                      // 48 ms later
    TEST_ASSERT_EQUAL_INT(0, n_i2c_calls);

    (void)app_step(&app, 0x00000022u);                      // 50 ms later
    TEST_ASSERT_EQUAL_INT(1, n_i2c_calls);
}

// ---- app_step: what it sends ----

static void test_step_sends_the_reading_as_a_line(void) {
    start_app();
    const uint8_t capture[6] = {0xFB, 0xFC, 0x03, 0x80, 0x42, 0xA0};
    memcpy(mpu_accel_bytes, capture, 6);

    (void)app_step(&app, 50u);

    take_sent();
    TEST_ASSERT_EQUAL_STRING("ax=-62 ay=54 az=1041 \n", sent);
}

static void test_step_counts_the_bytes_the_transmit_ring_had_no_room_for(void) {
    start_app();
    const uint8_t filler[250] = {0};
    TEST_ASSERT_EQUAL_UINT32(250u, serial_write(&serial, filler, sizeof filler));

    (void)app_step(&app, 50u);

    // "ax=0 ay=0 az=0 \n" is 16 characters, 6 of them fit
    TEST_ASSERT_EQUAL_UINT32(6u, ring_buffer_count(&serial.tx) - 250u);
    TEST_ASSERT_EQUAL_UINT32(10u, app.tx_dropped);
}

// ---- app_step: the servo ----

static void test_step_moves_the_servo_to_the_tilt(void) {
    start_app();
    set_accel_x_raw(16384);                                 // +1000 mg, a full tilt

    (void)app_step(&app, 50u);

    TEST_ASSERT_EQUAL_UINT32(CCR_FOR(180), tim_regs.CCR1);
    TEST_ASSERT_EQUAL_INT16(180, app.last_angle);

    set_accel_x_raw(-16384);
    (void)app_step(&app, 100u);

    TEST_ASSERT_EQUAL_UINT32(CCR_FOR(0), tim_regs.CCR1);
    TEST_ASSERT_EQUAL_INT16(0, app.last_angle);
}

static void test_step_leaves_the_servo_alone_for_a_change_under_3_degrees(void) {
    start_app();
    set_accel_x_raw(360);                                   // 21 mg -> 91 degrees

    (void)app_step(&app, 50u);

    TEST_ASSERT_EQUAL_UINT32(CCR_FOR(90), tim_regs.CCR1);
    TEST_ASSERT_EQUAL_INT16(90, app.last_angle);
    TEST_ASSERT_TRUE(take_sent() > 0u);                     // the reading is sent all the same
}

static void test_step_moves_the_servo_at_exactly_3_degrees(void) {
    start_app();
    set_accel_x_raw(574);                                   // 35 mg -> 93 degrees

    (void)app_step(&app, 50u);

    TEST_ASSERT_EQUAL_UINT32(CCR_FOR(93), tim_regs.CCR1);
    TEST_ASSERT_EQUAL_INT16(93, app.last_angle);
}

static void test_step_with_a_failed_read_sends_nothing_and_moves_nothing_and_tries_again(void) {
    start_app();
    set_accel_x_raw(16384);
    i2c_fail_at = 0;

    (void)app_step(&app, 50u);

    TEST_ASSERT_EQUAL_UINT32(0u, ring_buffer_count(&serial.tx));
    TEST_ASSERT_EQUAL_UINT32(CCR_FOR(90), tim_regs.CCR1);

    i2c_fail_at = -1;
    (void)app_step(&app, 100u);                              // the next period works again

    TEST_ASSERT_EQUAL_UINT32(CCR_FOR(180), tim_regs.CCR1);
    TEST_ASSERT_TRUE(take_sent() > 0u);
}

static void test_step_with_a_failed_servo_move_sends_nothing_and_keeps_the_old_angle(void) {
    start_app();
    set_accel_x_raw(16384);
    tim_regs.ARR = 100u;                                     // no pulse fits any more

    (void)app_step(&app, 50u);

    TEST_ASSERT_EQUAL_INT16(90, app.last_angle);
    TEST_ASSERT_EQUAL_UINT32(0u, ring_buffer_count(&serial.tx));
}

// ---- app_step: the echo ----

static void test_step_echoes_a_received_byte_and_says_so(void) {
    start_app();
    byte_arrives(0x41u);

    TEST_ASSERT_TRUE(app_step(&app, 0u));

    take_sent();
    TEST_ASSERT_EQUAL_STRING("A", sent);
    TEST_ASSERT_FALSE(app_step(&app, 0u));                   // one byte, one echo
}

static void test_step_echoes_one_byte_per_step(void) {
    start_app();
    byte_arrives('a');
    byte_arrives('b');

    TEST_ASSERT_TRUE(app_step(&app, 0u));
    TEST_ASSERT_EQUAL_UINT32(1u, ring_buffer_count(&serial.tx));
    TEST_ASSERT_TRUE(app_step(&app, 0u));
    TEST_ASSERT_FALSE(app_step(&app, 0u));

    take_sent();
    TEST_ASSERT_EQUAL_STRING("ab", sent);
}

static void test_step_does_both_the_reading_and_the_echo_in_one_pass(void) {
    start_app();
    byte_arrives('x');

    TEST_ASSERT_TRUE(app_step(&app, 50u));

    take_sent();
    TEST_ASSERT_EQUAL_CHAR('a', sent[0]);                    // the reading went first
    TEST_ASSERT_EQUAL_CHAR('x', sent[strlen(sent) - 1u]);    // the echo is last
}

static void test_step_without_an_app_does_nothing(void) {
    TEST_ASSERT_FALSE(app_step(nullptr, 50u));
}

// ---- app_format_accel_line ----

#define LINE_FILL 0xAA

static char line[64];

static void check_line(const Mpu6050_AccelMg *mg, const char *expected) {
    memset(line, LINE_FILL, sizeof line);
    size_t len = strlen(expected);

    size_t n = app_format_accel_line(mg, line, sizeof line);

    TEST_ASSERT_EQUAL_UINT32(len, n);
    TEST_ASSERT_EQUAL_MEMORY(expected, line, len);
    TEST_ASSERT_EQUAL_HEX8(LINE_FILL, (uint8_t)line[len]);      // no terminator, no overrun
}

static void test_format_line_for_the_board_capture(void) {
    Mpu6050_AccelMg mg = {-62, 54, 1041};

    check_line(&mg, "ax=-62 ay=54 az=1041 \n");
}

static void test_format_line_for_zeros(void) {
    Mpu6050_AccelMg mg = {0, 0, 0};

    check_line(&mg, "ax=0 ay=0 az=0 \n");
}

static void test_format_line_axes_are_not_swapped(void) {
    Mpu6050_AccelMg mg = {1, 22, 333};

    check_line(&mg, "ax=1 ay=22 az=333 \n");
}

static void test_format_line_longest_possible_is_46_characters(void) {
    Mpu6050_AccelMg mg = {INT32_MIN, INT32_MIN, INT32_MIN};

    check_line(&mg, "ax=-2147483648 ay=-2147483648 az=-2147483648 \n");
}

static void test_format_line_exact_capacity_succeeds(void) {
    Mpu6050_AccelMg mg = {-62, 54, 1041};
    memset(line, LINE_FILL, sizeof line);

    TEST_ASSERT_EQUAL_UINT32(22, app_format_accel_line(&mg, line, 22));
    TEST_ASSERT_EQUAL_MEMORY("ax=-62 ay=54 az=1041 \n", line, 22);
    TEST_ASSERT_EQUAL_HEX8(LINE_FILL, (uint8_t)line[22]);
}

static void test_format_line_any_smaller_capacity_returns_zero_and_never_overruns(void) {
    Mpu6050_AccelMg mg = {-62, 54, 1041};

    for (size_t cap = 0; cap < 22; cap++) {
        memset(line, LINE_FILL, sizeof line);

        TEST_ASSERT_EQUAL_UINT32(0, app_format_accel_line(&mg, line, cap));
        for (size_t i = cap; i < sizeof line; i++) {
            TEST_ASSERT_EQUAL_HEX8(LINE_FILL, (uint8_t)line[i]);
        }
    }
}

static void test_format_line_worst_case_one_byte_short_returns_zero(void) {
    Mpu6050_AccelMg mg = {INT32_MIN, INT32_MIN, INT32_MIN};
    memset(line, LINE_FILL, sizeof line);

    TEST_ASSERT_EQUAL_UINT32(0, app_format_accel_line(&mg, line, 45));
    TEST_ASSERT_EQUAL_HEX8(LINE_FILL, (uint8_t)line[45]);
}

static void test_format_line_null_arguments_return_zero(void) {
    Mpu6050_AccelMg mg = {1, 2, 3};

    TEST_ASSERT_EQUAL_UINT32(0, app_format_accel_line(nullptr, line, sizeof line));
    TEST_ASSERT_EQUAL_UINT32(0, app_format_accel_line(&mg, nullptr, sizeof line));
}

// ---- app_tilt_to_angle: +-1000 mg (a full 90 degree tilt) onto 0..180 degrees ----

static void test_tilt_ends_and_middle(void) {
    TEST_ASSERT_EQUAL_INT32(0, (int32_t)app_tilt_to_angle(-1000));
    TEST_ASSERT_EQUAL_INT32(90, (int32_t)app_tilt_to_angle(0));
    TEST_ASSERT_EQUAL_INT32(180, (int32_t)app_tilt_to_angle(1000));
}

static void test_tilt_quarters(void) {
    TEST_ASSERT_EQUAL_INT32(45, (int32_t)app_tilt_to_angle(-500));
    TEST_ASSERT_EQUAL_INT32(135, (int32_t)app_tilt_to_angle(500));
}

static void test_tilt_is_truncated_not_rounded(void) {
    TEST_ASSERT_EQUAL_INT32(90, (int32_t)app_tilt_to_angle(1));     // 90.09
    TEST_ASSERT_EQUAL_INT32(89, (int32_t)app_tilt_to_angle(-1));    // 89.91
    TEST_ASSERT_EQUAL_INT32(0, (int32_t)app_tilt_to_angle(-999));   // 0.09
    TEST_ASSERT_EQUAL_INT32(179, (int32_t)app_tilt_to_angle(999));  // 179.91
}

static void test_tilt_below_minus_1000_stays_at_zero(void) {
    // an accelerometer can read past 1 g (shocks, noise): the mapping must not wrap around
    TEST_ASSERT_EQUAL_INT32(0, (int32_t)app_tilt_to_angle(-1001));
    TEST_ASSERT_EQUAL_INT32(0, (int32_t)app_tilt_to_angle(-2000));
    TEST_ASSERT_EQUAL_INT32(0, (int32_t)app_tilt_to_angle(-32768000));
}

static void test_tilt_above_plus_1000_stays_at_180(void) {
    TEST_ASSERT_EQUAL_INT32(180, (int32_t)app_tilt_to_angle(1001));
    TEST_ASSERT_EQUAL_INT32(180, (int32_t)app_tilt_to_angle(2000));
    TEST_ASSERT_EQUAL_INT32(180, (int32_t)app_tilt_to_angle(32767000));
}

static void test_tilt_extreme_int32_inputs_are_safe(void) {
    // mg + 1000 would overflow a signed 32-bit int here
    TEST_ASSERT_EQUAL_INT32(180, (int32_t)app_tilt_to_angle(INT32_MAX));
    TEST_ASSERT_EQUAL_INT32(0, (int32_t)app_tilt_to_angle(INT32_MIN));
}

static void test_tilt_never_decreases_and_never_leaves_0_to_180(void) {
    int32_t previous = -1;

    for (int32_t mg = -1500; mg <= 1500; mg++) {
        const int32_t angle = (int32_t)app_tilt_to_angle(mg);

        TEST_ASSERT_TRUE(angle >= 0 && angle <= 180);
        TEST_ASSERT_TRUE(angle >= previous);
        previous = angle;
    }
}

int main(void) {
    UNITY_BEGIN();

    RUN_TEST(test_init_brings_up_the_mpu6050_and_puts_the_servo_in_the_middle);
    RUN_TEST(test_init_with_null_arguments_touches_nothing);
    RUN_TEST(test_init_with_the_wrong_chip_is_an_mpu6050_failure_and_leaves_the_servo_alone);
    RUN_TEST(test_init_with_an_i2c_failure_is_an_mpu6050_failure);
    RUN_TEST(test_init_with_a_pwm_that_has_no_timer_is_a_servo_failure);
    RUN_TEST(test_init_with_a_period_too_short_for_the_start_angle_is_a_servo_failure);

    RUN_TEST(test_step_reads_nothing_before_the_period_is_over);
    RUN_TEST(test_step_reads_and_reports_once_per_period);
    RUN_TEST(test_step_keeps_the_rhythm_across_the_wrap_of_the_millisecond_counter);
    RUN_TEST(test_step_sends_the_reading_as_a_line);
    RUN_TEST(test_step_counts_the_bytes_the_transmit_ring_had_no_room_for);
    RUN_TEST(test_step_moves_the_servo_to_the_tilt);
    RUN_TEST(test_step_leaves_the_servo_alone_for_a_change_under_3_degrees);
    RUN_TEST(test_step_moves_the_servo_at_exactly_3_degrees);
    RUN_TEST(test_step_with_a_failed_read_sends_nothing_and_moves_nothing_and_tries_again);
    RUN_TEST(test_step_with_a_failed_servo_move_sends_nothing_and_keeps_the_old_angle);
    RUN_TEST(test_step_echoes_a_received_byte_and_says_so);
    RUN_TEST(test_step_echoes_one_byte_per_step);
    RUN_TEST(test_step_does_both_the_reading_and_the_echo_in_one_pass);
    RUN_TEST(test_step_without_an_app_does_nothing);

    RUN_TEST(test_format_line_for_the_board_capture);
    RUN_TEST(test_format_line_for_zeros);
    RUN_TEST(test_format_line_axes_are_not_swapped);
    RUN_TEST(test_format_line_longest_possible_is_46_characters);
    RUN_TEST(test_format_line_exact_capacity_succeeds);
    RUN_TEST(test_format_line_any_smaller_capacity_returns_zero_and_never_overruns);
    RUN_TEST(test_format_line_worst_case_one_byte_short_returns_zero);
    RUN_TEST(test_format_line_null_arguments_return_zero);

    RUN_TEST(test_tilt_ends_and_middle);
    RUN_TEST(test_tilt_quarters);
    RUN_TEST(test_tilt_is_truncated_not_rounded);
    RUN_TEST(test_tilt_below_minus_1000_stays_at_zero);
    RUN_TEST(test_tilt_above_plus_1000_stays_at_180);
    RUN_TEST(test_tilt_extreme_int32_inputs_are_safe);
    RUN_TEST(test_tilt_never_decreases_and_never_leaves_0_to_180);

    return UNITY_END();
}
