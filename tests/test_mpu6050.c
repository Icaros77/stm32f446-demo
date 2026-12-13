#include <stdbool.h>
#include <string.h>

#include "unity.h"
#include "stm32f4xx.h"
#include "mpu6050.h"

// ---- fake I2C: the real i2c.c is NOT linked, these replace it ----------------------------

typedef struct {
    bool is_write;
    I2c_t *bus;
    uint8_t addr;
    uint8_t reg;
    size_t len;
    uint8_t data0;
} Call;

static Call calls[16];
static int n_calls;
static int fail_at;               // index of the call that fails, -1 = none
static uint8_t whoami;
static uint8_t accel_bytes[6];

static I2C_TypeDef fake_regs;
static I2c_t bus;
static Mpu6050_t dev;

static void record(bool is_write, I2c_t *b, uint8_t addr, uint8_t reg, size_t len, uint8_t d0) {
    if (n_calls < 16) {
        calls[n_calls] = (Call){is_write, b, addr, reg, len, d0};
    }
    n_calls++;
}

I2C_STATUS i2c_write_reg(I2c_t *b, uint8_t addr, uint8_t reg, const uint8_t *data, size_t len) {
    int idx = n_calls;
    record(true, b, addr, reg, len, len > 0 ? data[0] : 0);
    return idx == fail_at ? I2C_ERR_NACK : I2C_OK;
}

I2C_STATUS i2c_read_regs(I2c_t *b, uint8_t addr, uint8_t reg, uint8_t *buf, size_t len) {
    int idx = n_calls;
    record(false, b, addr, reg, len, 0);
    if (idx == fail_at) {
        return I2C_ERR_NACK;
    }
    if (reg == 0x75 && len == 1) {
        buf[0] = whoami;
    } else if (reg == 0x3B && len == 6) {
        memcpy(buf, accel_bytes, 6);
    }
    return I2C_OK;
}

void setUp(void) {
    memset(calls, 0, sizeof calls);
    n_calls = 0;
    fail_at = -1;
    whoami = 0x68;
    memset(accel_bytes, 0, sizeof accel_bytes);
    fake_regs = (I2C_TypeDef){0};
    bus = (I2c_t){.inner = &fake_regs};
    dev = (Mpu6050_t){0};
}

void tearDown(void) {}

static void set_accel(uint8_t b0, uint8_t b1, uint8_t b2, uint8_t b3, uint8_t b4, uint8_t b5) {
    accel_bytes[0] = b0; accel_bytes[1] = b1; accel_bytes[2] = b2;
    accel_bytes[3] = b3; accel_bytes[4] = b4; accel_bytes[5] = b5;
}

// initialises dev for a range and forgets the init traffic
static void init_dev(MPU6050_RANGE range) {
    Mpu6050_Config cfg = MPU6050_CONFIG(0x68, range);
    TEST_ASSERT_EQUAL(MPU6050_OK, mpu6050_init(&dev, &bus, &cfg));
    n_calls = 0;
}

// ---- config macro -------------------------------------------------------------------------

static void test_config_macro_sets_fields(void) {
    Mpu6050_Config c = MPU6050_CONFIG(0x69, MPU6050_RANGE_8G);

    TEST_ASSERT_EQUAL_HEX8(0x69, c.addr);
    TEST_ASSERT_EQUAL(MPU6050_RANGE_8G, c.accel_range);
}

static void test_config_default_macro(void) {
    Mpu6050_Config c = MPU6050_CONFIG_0x68_RANGE_2G;

    TEST_ASSERT_EQUAL_HEX8(0x68, c.addr);
    TEST_ASSERT_EQUAL(MPU6050_RANGE_2G, c.accel_range);
}

// ---- init ---------------------------------------------------------------------------------

static void test_init_ok_stores_bus_and_address(void) {
    Mpu6050_Config cfg = MPU6050_CONFIG(0x69, MPU6050_RANGE_2G);

    TEST_ASSERT_EQUAL(MPU6050_OK, mpu6050_init(&dev, &bus, &cfg));
    TEST_ASSERT_EQUAL_PTR(&bus, dev.bus);
    TEST_ASSERT_EQUAL_HEX8(0x69, dev.addr);
}

static void test_init_sets_lsb_per_g_for_each_range(void) {
    const MPU6050_RANGE ranges[4] = {MPU6050_RANGE_2G, MPU6050_RANGE_4G, MPU6050_RANGE_8G, MPU6050_RANGE_16G};
    const int32_t lsb[4] = {16384, 8192, 4096, 2048};

    for (int i = 0; i < 4; i++) {
        setUp();
        Mpu6050_Config cfg = MPU6050_CONFIG(0x68, ranges[i]);

        TEST_ASSERT_EQUAL(MPU6050_OK, mpu6050_init(&dev, &bus, &cfg));
        TEST_ASSERT_EQUAL_INT32(lsb[i], dev.lsb_per_g);
    }
}

static void test_init_first_reads_who_am_i(void) {
    Mpu6050_Config cfg = MPU6050_CONFIG(0x68, MPU6050_RANGE_2G);

    (void)mpu6050_init(&dev, &bus, &cfg);

    TEST_ASSERT_FALSE(calls[0].is_write);
    TEST_ASSERT_EQUAL_PTR(&bus, calls[0].bus);
    TEST_ASSERT_EQUAL_HEX8(0x68, calls[0].addr);
    TEST_ASSERT_EQUAL_HEX8(0x75, calls[0].reg);
    TEST_ASSERT_EQUAL_UINT32(1, calls[0].len);
}

static void test_init_wakes_the_chip_after_the_id_check(void) {
    Mpu6050_Config cfg = MPU6050_CONFIG(0x68, MPU6050_RANGE_2G);

    (void)mpu6050_init(&dev, &bus, &cfg);

    TEST_ASSERT_TRUE(calls[1].is_write);
    TEST_ASSERT_EQUAL_HEX8(0x68, calls[1].addr);
    TEST_ASSERT_EQUAL_HEX8(0x6B, calls[1].reg);
    TEST_ASSERT_EQUAL_UINT32(1, calls[1].len);
    TEST_ASSERT_EQUAL_HEX8(0x00, calls[1].data0);
}

static void test_init_writes_accel_config_range_in_bits_4_3(void) {
    const MPU6050_RANGE ranges[4] = {MPU6050_RANGE_2G, MPU6050_RANGE_4G, MPU6050_RANGE_8G, MPU6050_RANGE_16G};
    const uint8_t expected[4] = {0x00, 0x08, 0x10, 0x18};

    for (int i = 0; i < 4; i++) {
        setUp();
        Mpu6050_Config cfg = MPU6050_CONFIG(0x68, ranges[i]);

        (void)mpu6050_init(&dev, &bus, &cfg);

        TEST_ASSERT_TRUE(calls[2].is_write);
        TEST_ASSERT_EQUAL_HEX8(0x1C, calls[2].reg);
        TEST_ASSERT_EQUAL_UINT32(1, calls[2].len);
        TEST_ASSERT_EQUAL_HEX8(expected[i], calls[2].data0);
    }
}

static void test_init_makes_exactly_three_i2c_calls(void) {
    Mpu6050_Config cfg = MPU6050_CONFIG(0x68, MPU6050_RANGE_4G);

    (void)mpu6050_init(&dev, &bus, &cfg);

    TEST_ASSERT_EQUAL_INT(3, n_calls);
}

static void test_init_uses_the_configured_address_everywhere(void) {
    Mpu6050_Config cfg = MPU6050_CONFIG(0x69, MPU6050_RANGE_2G);

    (void)mpu6050_init(&dev, &bus, &cfg);

    TEST_ASSERT_EQUAL_HEX8(0x69, calls[0].addr);
    TEST_ASSERT_EQUAL_HEX8(0x69, calls[1].addr);
    TEST_ASSERT_EQUAL_HEX8(0x69, calls[2].addr);
}

static void test_init_wrong_id_returns_bad_id_and_writes_nothing(void) {
    whoami = 0x70;
    Mpu6050_Config cfg = MPU6050_CONFIG(0x68, MPU6050_RANGE_2G);

    TEST_ASSERT_EQUAL(MPU6050_ERR_BAD_ID, mpu6050_init(&dev, &bus, &cfg));
    TEST_ASSERT_EQUAL_INT(1, n_calls);
}

static void test_init_i2c_failure_on_any_step_returns_err_i2c_and_stops(void) {
    for (int step = 0; step < 3; step++) {
        setUp();
        fail_at = step;
        Mpu6050_Config cfg = MPU6050_CONFIG(0x68, MPU6050_RANGE_2G);

        TEST_ASSERT_EQUAL(MPU6050_ERR_I2C, mpu6050_init(&dev, &bus, &cfg));
        TEST_ASSERT_EQUAL_INT(step + 1, n_calls);
    }
}

static void test_init_null_arguments_return_arg_without_i2c_traffic(void) {
    Mpu6050_Config cfg = MPU6050_CONFIG(0x68, MPU6050_RANGE_2G);
    I2c_t unbound = {0};

    TEST_ASSERT_EQUAL(MPU6050_ERR_ARG, mpu6050_init(nullptr, &bus, &cfg));
    TEST_ASSERT_EQUAL(MPU6050_ERR_ARG, mpu6050_init(&dev, nullptr, &cfg));
    TEST_ASSERT_EQUAL(MPU6050_ERR_ARG, mpu6050_init(&dev, &unbound, &cfg));
    TEST_ASSERT_EQUAL(MPU6050_ERR_ARG, mpu6050_init(&dev, &bus, nullptr));
    TEST_ASSERT_EQUAL_INT(0, n_calls);
}

static void test_init_address_above_7_bits_is_rejected(void) {
    Mpu6050_Config cfg = MPU6050_CONFIG(0x80, MPU6050_RANGE_2G);

    TEST_ASSERT_EQUAL(MPU6050_ERR_ARG, mpu6050_init(&dev, &bus, &cfg));
    TEST_ASSERT_EQUAL_INT(0, n_calls);
}

static void test_init_address_0x7f_is_accepted(void) {
    Mpu6050_Config cfg = MPU6050_CONFIG(0x7F, MPU6050_RANGE_2G);

    TEST_ASSERT_EQUAL(MPU6050_OK, mpu6050_init(&dev, &bus, &cfg));
}

static void test_init_invalid_range_is_rejected_without_i2c_traffic(void) {
    Mpu6050_Config cfg = MPU6050_CONFIG(0x68, (MPU6050_RANGE)4);

    TEST_ASSERT_EQUAL(MPU6050_ERR_ARG, mpu6050_init(&dev, &bus, &cfg));
    TEST_ASSERT_EQUAL_INT(0, n_calls);

    cfg.accel_range = (MPU6050_RANGE)77;
    TEST_ASSERT_EQUAL(MPU6050_ERR_ARG, mpu6050_init(&dev, &bus, &cfg));
    TEST_ASSERT_EQUAL_INT(0, n_calls);
}

// ---- read_accel_raw -----------------------------------------------------------------------

static void test_raw_reads_six_bytes_from_accel_xout_h(void) {
    init_dev(MPU6050_RANGE_2G);
    Mpu6050_AccelRaw raw;

    TEST_ASSERT_EQUAL(MPU6050_OK, mpu6050_read_accel_raw(&dev, &raw));

    TEST_ASSERT_EQUAL_INT(1, n_calls);
    TEST_ASSERT_FALSE(calls[0].is_write);
    TEST_ASSERT_EQUAL_PTR(&bus, calls[0].bus);
    TEST_ASSERT_EQUAL_HEX8(0x68, calls[0].addr);
    TEST_ASSERT_EQUAL_HEX8(0x3B, calls[0].reg);
    TEST_ASSERT_EQUAL_UINT32(6, calls[0].len);
}

static void test_raw_assembles_axes_high_byte_first(void) {
    init_dev(MPU6050_RANGE_2G);
    set_accel(0x12, 0x34, 0x56, 0x78, 0x1A, 0xBC);
    Mpu6050_AccelRaw raw;

    (void)mpu6050_read_accel_raw(&dev, &raw);

    TEST_ASSERT_EQUAL_INT16(0x1234, raw.x);
    TEST_ASSERT_EQUAL_INT16(0x5678, raw.y);
    TEST_ASSERT_EQUAL_INT16(0x1ABC, raw.z);
}

static void test_raw_is_signed(void) {
    init_dev(MPU6050_RANGE_2G);
    set_accel(0xFF, 0xFF, 0x80, 0x00, 0x7F, 0xFF);
    Mpu6050_AccelRaw raw;

    (void)mpu6050_read_accel_raw(&dev, &raw);

    TEST_ASSERT_EQUAL_INT16(-1, raw.x);
    TEST_ASSERT_EQUAL_INT16(-32768, raw.y);
    TEST_ASSERT_EQUAL_INT16(32767, raw.z);
}

static void test_raw_low_byte_is_not_sign_extended(void) {
    init_dev(MPU6050_RANGE_2G);
    set_accel(0x00, 0xFF, 0x01, 0x80, 0x00, 0x01);
    Mpu6050_AccelRaw raw;

    (void)mpu6050_read_accel_raw(&dev, &raw);

    TEST_ASSERT_EQUAL_INT16(255, raw.x);
    TEST_ASSERT_EQUAL_INT16(384, raw.y);
    TEST_ASSERT_EQUAL_INT16(1, raw.z);
}

static void test_raw_matches_the_logic_analyzer_capture(void) {
    // bytes decoded from the board: FB FC 03 80 42 A0
    init_dev(MPU6050_RANGE_2G);
    set_accel(0xFB, 0xFC, 0x03, 0x80, 0x42, 0xA0);
    Mpu6050_AccelRaw raw;

    (void)mpu6050_read_accel_raw(&dev, &raw);

    TEST_ASSERT_EQUAL_INT16(-1028, raw.x);
    TEST_ASSERT_EQUAL_INT16(896, raw.y);
    TEST_ASSERT_EQUAL_INT16(17056, raw.z);
}

static void test_raw_i2c_failure_returns_err_i2c_and_leaves_output(void) {
    init_dev(MPU6050_RANGE_2G);
    fail_at = 0;
    Mpu6050_AccelRaw raw = {111, 222, 333};

    TEST_ASSERT_EQUAL(MPU6050_ERR_I2C, mpu6050_read_accel_raw(&dev, &raw));
    TEST_ASSERT_EQUAL_INT16(111, raw.x);
    TEST_ASSERT_EQUAL_INT16(222, raw.y);
    TEST_ASSERT_EQUAL_INT16(333, raw.z);
}

static void test_raw_null_and_uninitialised_device_return_arg(void) {
    Mpu6050_AccelRaw raw;
    Mpu6050_t blank = {0};

    TEST_ASSERT_EQUAL(MPU6050_ERR_ARG, mpu6050_read_accel_raw(nullptr, &raw));
    TEST_ASSERT_EQUAL(MPU6050_ERR_ARG, mpu6050_read_accel_raw(&dev, nullptr));
    TEST_ASSERT_EQUAL(MPU6050_ERR_ARG, mpu6050_read_accel_raw(&blank, &raw));
    TEST_ASSERT_EQUAL_INT(0, n_calls);
}

// ---- read_accel_mg ------------------------------------------------------------------------

static void test_mg_one_g_at_2g_range_is_1000(void) {
    init_dev(MPU6050_RANGE_2G);
    set_accel(0x40, 0x00, 0x00, 0x00, 0x00, 0x00);
    Mpu6050_AccelMg mg;

    TEST_ASSERT_EQUAL(MPU6050_OK, mpu6050_read_accel_mg(&dev, &mg));
    TEST_ASSERT_EQUAL_INT32(1000, mg.x_mg);
    TEST_ASSERT_EQUAL_INT32(0, mg.y_mg);
    TEST_ASSERT_EQUAL_INT32(0, mg.z_mg);
}

static void test_mg_negative_values_stay_negative(void) {
    // this is the signed/unsigned trap: lsb_per_g must not turn the product unsigned
    init_dev(MPU6050_RANGE_2G);
    set_accel(0xC0, 0x00, 0x00, 0x00, 0x00, 0x00);   // -16384
    Mpu6050_AccelMg mg;

    (void)mpu6050_read_accel_mg(&dev, &mg);

    TEST_ASSERT_EQUAL_INT32(-1000, mg.x_mg);
}

static void test_mg_matches_the_logic_analyzer_capture(void) {
    init_dev(MPU6050_RANGE_2G);
    set_accel(0xFB, 0xFC, 0x03, 0x80, 0x42, 0xA0);
    Mpu6050_AccelMg mg;

    (void)mpu6050_read_accel_mg(&dev, &mg);

    // -1028*1000/16384 = -62.7 -> -62, 896 -> 54.7 -> 54, 17056 -> 1041.0 -> 1041
    TEST_ASSERT_EQUAL_INT32(-62, mg.x_mg);
    TEST_ASSERT_EQUAL_INT32(54, mg.y_mg);
    TEST_ASSERT_EQUAL_INT32(1041, mg.z_mg);
}

static void test_mg_scales_with_the_configured_range(void) {
    const MPU6050_RANGE ranges[4] = {MPU6050_RANGE_2G, MPU6050_RANGE_4G, MPU6050_RANGE_8G, MPU6050_RANGE_16G};
    const int32_t expected[4] = {1000 * 2, 1000 * 4, 1000 * 8, 1000 * 16};  // raw 16384 = full scale / (range/2)

    // raw 16384: 2g range -> 1000 mg, 4g -> 2000, 8g -> 4000, 16g -> 8000
    const int32_t want[4] = {1000, 2000, 4000, 8000};
    (void)expected;

    for (int i = 0; i < 4; i++) {
        setUp();
        init_dev(ranges[i]);
        set_accel(0x40, 0x00, 0x40, 0x00, 0x40, 0x00);
        Mpu6050_AccelMg mg;

        (void)mpu6050_read_accel_mg(&dev, &mg);

        TEST_ASSERT_EQUAL_INT32(want[i], mg.x_mg);
        TEST_ASSERT_EQUAL_INT32(want[i], mg.y_mg);
        TEST_ASSERT_EQUAL_INT32(want[i], mg.z_mg);
    }
}

static void test_mg_extremes_do_not_overflow(void) {
    init_dev(MPU6050_RANGE_2G);
    set_accel(0x80, 0x00, 0x7F, 0xFF, 0x00, 0x00);
    Mpu6050_AccelMg mg;

    (void)mpu6050_read_accel_mg(&dev, &mg);

    TEST_ASSERT_EQUAL_INT32(-2000, mg.x_mg);
    TEST_ASSERT_EQUAL_INT32(1999, mg.y_mg);     // 32767000 / 16384 = 1999.9
}

static void test_mg_extreme_at_16g_range(void) {
    init_dev(MPU6050_RANGE_16G);
    set_accel(0x80, 0x00, 0x00, 0x00, 0x00, 0x00);
    Mpu6050_AccelMg mg;

    (void)mpu6050_read_accel_mg(&dev, &mg);

    TEST_ASSERT_EQUAL_INT32(-16000, mg.x_mg);
}

static void test_mg_truncates_toward_zero(void) {
    init_dev(MPU6050_RANGE_2G);
    set_accel(0x00, 0x01, 0xFF, 0xFF, 0x00, 0x00);   // +1 and -1 counts
    Mpu6050_AccelMg mg;

    (void)mpu6050_read_accel_mg(&dev, &mg);

    TEST_ASSERT_EQUAL_INT32(0, mg.x_mg);
    TEST_ASSERT_EQUAL_INT32(0, mg.y_mg);
}

static void test_mg_i2c_failure_returns_err_i2c_and_leaves_output(void) {
    init_dev(MPU6050_RANGE_2G);
    fail_at = 0;
    Mpu6050_AccelMg mg = {7, 8, 9};

    TEST_ASSERT_EQUAL(MPU6050_ERR_I2C, mpu6050_read_accel_mg(&dev, &mg));
    TEST_ASSERT_EQUAL_INT32(7, mg.x_mg);
    TEST_ASSERT_EQUAL_INT32(8, mg.y_mg);
    TEST_ASSERT_EQUAL_INT32(9, mg.z_mg);
}

static void test_mg_null_and_uninitialised_device_return_arg(void) {
    Mpu6050_AccelMg mg;
    Mpu6050_t blank = {0};

    TEST_ASSERT_EQUAL(MPU6050_ERR_ARG, mpu6050_read_accel_mg(nullptr, &mg));
    TEST_ASSERT_EQUAL(MPU6050_ERR_ARG, mpu6050_read_accel_mg(&dev, nullptr));
    TEST_ASSERT_EQUAL(MPU6050_ERR_ARG, mpu6050_read_accel_mg(&blank, &mg));
    TEST_ASSERT_EQUAL_INT(0, n_calls);
}

int main(void) {
    UNITY_BEGIN();

    RUN_TEST(test_config_macro_sets_fields);
    RUN_TEST(test_config_default_macro);

    RUN_TEST(test_init_ok_stores_bus_and_address);
    RUN_TEST(test_init_sets_lsb_per_g_for_each_range);
    RUN_TEST(test_init_first_reads_who_am_i);
    RUN_TEST(test_init_wakes_the_chip_after_the_id_check);
    RUN_TEST(test_init_writes_accel_config_range_in_bits_4_3);
    RUN_TEST(test_init_makes_exactly_three_i2c_calls);
    RUN_TEST(test_init_uses_the_configured_address_everywhere);
    RUN_TEST(test_init_wrong_id_returns_bad_id_and_writes_nothing);
    RUN_TEST(test_init_i2c_failure_on_any_step_returns_err_i2c_and_stops);
    RUN_TEST(test_init_null_arguments_return_arg_without_i2c_traffic);
    RUN_TEST(test_init_address_above_7_bits_is_rejected);
    RUN_TEST(test_init_address_0x7f_is_accepted);
    RUN_TEST(test_init_invalid_range_is_rejected_without_i2c_traffic);

    RUN_TEST(test_raw_reads_six_bytes_from_accel_xout_h);
    RUN_TEST(test_raw_assembles_axes_high_byte_first);
    RUN_TEST(test_raw_is_signed);
    RUN_TEST(test_raw_low_byte_is_not_sign_extended);
    RUN_TEST(test_raw_matches_the_logic_analyzer_capture);
    RUN_TEST(test_raw_i2c_failure_returns_err_i2c_and_leaves_output);
    RUN_TEST(test_raw_null_and_uninitialised_device_return_arg);

    RUN_TEST(test_mg_one_g_at_2g_range_is_1000);
    RUN_TEST(test_mg_negative_values_stay_negative);
    RUN_TEST(test_mg_matches_the_logic_analyzer_capture);
    RUN_TEST(test_mg_scales_with_the_configured_range);
    RUN_TEST(test_mg_extremes_do_not_overflow);
    RUN_TEST(test_mg_extreme_at_16g_range);
    RUN_TEST(test_mg_truncates_toward_zero);
    RUN_TEST(test_mg_i2c_failure_returns_err_i2c_and_leaves_output);
    RUN_TEST(test_mg_null_and_uninitialised_device_return_arg);

    return UNITY_END();
}
