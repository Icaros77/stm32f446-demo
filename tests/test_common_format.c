#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "common.h"

#define FILL 0xAA

static char buf[32];

void setUp(void) {
    memset(buf, FILL, sizeof buf);
}

void tearDown(void) {}

// formats value into the 32-byte buffer and checks the text, the returned length,
// and that nothing was written past it (no terminator, no overrun)
static void check(int32_t value, const char *expected) {
    size_t len = strlen(expected);

    size_t n = common_format_i32(value, buf, sizeof buf);

    TEST_ASSERT_EQUAL_UINT32(len, n);
    TEST_ASSERT_EQUAL_MEMORY(expected, buf, len);
    TEST_ASSERT_EQUAL_HEX8(FILL, (uint8_t)buf[len]);
}

static void test_zero(void)            { check(0, "0"); }
static void test_single_digits(void)   { check(1, "1"); setUp(); check(9, "9"); }
static void test_two_digits(void)      { check(10, "10"); setUp(); check(99, "99"); }
static void test_three_digits(void)    { check(100, "100"); setUp(); check(123, "123"); }
static void test_digits_not_reversed(void) { check(1234, "1234"); setUp(); check(9876, "9876"); }
static void test_the_accel_value(void) { check(1041, "1041"); }
static void test_negative_one(void)    { check(-1, "-1"); }
static void test_negative_small(void)  { check(-62, "-62"); }
static void test_negative_large(void)  { check(-16000, "-16000"); }
static void test_int32_max(void)       { check(INT32_MAX, "2147483647"); }
static void test_int32_min(void)       { check(INT32_MIN, "-2147483648"); }

static void test_minus_sign_is_ascii_45(void) {
    (void)common_format_i32(-5, buf, sizeof buf);

    TEST_ASSERT_EQUAL_UINT8(45, (uint8_t)buf[0]);
    TEST_ASSERT_EQUAL_UINT8('5', (uint8_t)buf[1]);
}

static void test_digits_are_ascii_48_to_57(void) {
    size_t n = common_format_i32(1234567890, buf, sizeof buf);

    TEST_ASSERT_EQUAL_UINT32(10, n);
    TEST_ASSERT_EQUAL_UINT8(49, (uint8_t)buf[0]);
    TEST_ASSERT_EQUAL_UINT8(48, (uint8_t)buf[9]);
}

static void test_no_terminator_is_written(void) {
    (void)common_format_i32(42, buf, sizeof buf);

    TEST_ASSERT_EQUAL_HEX8(FILL, (uint8_t)buf[2]);
}

static void test_exact_capacity_positive_succeeds(void) {
    TEST_ASSERT_EQUAL_UINT32(4, common_format_i32(1041, buf, 4));
    TEST_ASSERT_EQUAL_MEMORY("1041", buf, 4);
    TEST_ASSERT_EQUAL_HEX8(FILL, (uint8_t)buf[4]);
}

static void test_exact_capacity_negative_succeeds(void) {
    TEST_ASSERT_EQUAL_UINT32(3, common_format_i32(-62, buf, 3));
    TEST_ASSERT_EQUAL_MEMORY("-62", buf, 3);
    TEST_ASSERT_EQUAL_HEX8(FILL, (uint8_t)buf[3]);
}

static void test_one_byte_too_small_returns_zero_and_leaves_buffer(void) {
    TEST_ASSERT_EQUAL_UINT32(0, common_format_i32(1041, buf, 3));
    TEST_ASSERT_EQUAL_HEX8(FILL, (uint8_t)buf[0]);
    TEST_ASSERT_EQUAL_HEX8(FILL, (uint8_t)buf[1]);
    TEST_ASSERT_EQUAL_HEX8(FILL, (uint8_t)buf[2]);
}

static void test_negative_one_byte_too_small_leaves_buffer(void) {
    // the sign must not be written before the capacity is known to be enough
    TEST_ASSERT_EQUAL_UINT32(0, common_format_i32(-62, buf, 2));
    TEST_ASSERT_EQUAL_HEX8(FILL, (uint8_t)buf[0]);
    TEST_ASSERT_EQUAL_HEX8(FILL, (uint8_t)buf[1]);
}

static void test_int32_min_needs_11_bytes(void) {
    TEST_ASSERT_EQUAL_UINT32(0, common_format_i32(INT32_MIN, buf, 10));
    TEST_ASSERT_EQUAL_HEX8(FILL, (uint8_t)buf[0]);
    TEST_ASSERT_EQUAL_UINT32(11, common_format_i32(INT32_MIN, buf, 11));
}

static void test_zero_with_capacity_one(void) {
    TEST_ASSERT_EQUAL_UINT32(1, common_format_i32(0, buf, 1));
    TEST_ASSERT_EQUAL_UINT8('0', (uint8_t)buf[0]);
    TEST_ASSERT_EQUAL_HEX8(FILL, (uint8_t)buf[1]);
}

static void test_zero_capacity_returns_zero(void) {
    TEST_ASSERT_EQUAL_UINT32(0, common_format_i32(5, buf, 0));
    TEST_ASSERT_EQUAL_HEX8(FILL, (uint8_t)buf[0]);
}

static void test_null_buffer_returns_zero(void) {
    TEST_ASSERT_EQUAL_UINT32(0, common_format_i32(5, nullptr, 32));
}

static void test_successive_calls_build_a_line(void) {
    char line[32];
    size_t pos = 0;

    memcpy(&line[pos], "ax=", 3); pos += 3;
    pos += common_format_i32(-62, &line[pos], sizeof line - pos);
    line[pos++] = ' ';
    memcpy(&line[pos], "az=", 3); pos += 3;
    pos += common_format_i32(1041, &line[pos], sizeof line - pos);
    line[pos++] = '\n';

    TEST_ASSERT_EQUAL_UINT32(15, pos);
    TEST_ASSERT_EQUAL_MEMORY("ax=-62 az=1041\n", line, 15);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_zero);
    RUN_TEST(test_single_digits);
    RUN_TEST(test_two_digits);
    RUN_TEST(test_three_digits);
    RUN_TEST(test_digits_not_reversed);
    RUN_TEST(test_the_accel_value);
    RUN_TEST(test_negative_one);
    RUN_TEST(test_negative_small);
    RUN_TEST(test_negative_large);
    RUN_TEST(test_int32_max);
    RUN_TEST(test_int32_min);
    RUN_TEST(test_minus_sign_is_ascii_45);
    RUN_TEST(test_digits_are_ascii_48_to_57);
    RUN_TEST(test_no_terminator_is_written);
    RUN_TEST(test_exact_capacity_positive_succeeds);
    RUN_TEST(test_exact_capacity_negative_succeeds);
    RUN_TEST(test_one_byte_too_small_returns_zero_and_leaves_buffer);
    RUN_TEST(test_negative_one_byte_too_small_leaves_buffer);
    RUN_TEST(test_int32_min_needs_11_bytes);
    RUN_TEST(test_zero_with_capacity_one);
    RUN_TEST(test_zero_capacity_returns_zero);
    RUN_TEST(test_null_buffer_returns_zero);
    RUN_TEST(test_successive_calls_build_a_line);
    return UNITY_END();
}
