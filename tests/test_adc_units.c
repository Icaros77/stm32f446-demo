//
// Tests for adc_units: counts to millivolts, VDDA, battery voltage and temperature.
//
// Pure arithmetic, so no fake register is needed. Every expected value was worked out separately
// from the code, as an exact fraction rounded to the nearest, and is written here as a literal:
//   volts = counts * VDDA / full scale, the full scale being 4095, 1023, 255 and 63 for 12, 10, 8
//   and 6 bit; VDDA = 3300 mV * VREFINT_CAL / reading; the temperature line runs through
//   (TS_CAL1, 30 degrees) and (TS_CAL2, 110 degrees) with the reading scaled to 3.3 V.

#include <stdbool.h>
#include <stdint.h>

#include "unity.h"
#include "adc_units.h"

void setUp(void) {}
void tearDown(void) {}

static const Adc_Factory_t round_numbers = {.vrefint_cal = 1501u, .ts_cal1 = 1000u, .ts_cal2 = 1300u};
static const Adc_Factory_t realistic = {.vrefint_cal = 1501u, .ts_cal1 = 959u, .ts_cal2 = 1207u};

/* ---- adc_raw_to_mv ------------------------------------------------------- */

void test_raw_to_mv_the_full_scale_is_vdda(void) {
    TEST_ASSERT_EQUAL_UINT32(3300u, adc_raw_to_mv(4095u, 3300u, ADC_RES_12BIT));
    TEST_ASSERT_EQUAL_UINT32(3300u, adc_raw_to_mv(1023u, 3300u, ADC_RES_10BIT));
    TEST_ASSERT_EQUAL_UINT32(3300u, adc_raw_to_mv(255u, 3300u, ADC_RES_8BIT));
    TEST_ASSERT_EQUAL_UINT32(3300u, adc_raw_to_mv(63u, 3300u, ADC_RES_6BIT));
}

void test_raw_to_mv_zero_is_zero(void) {
    TEST_ASSERT_EQUAL_UINT32(0u, adc_raw_to_mv(0u, 3300u, ADC_RES_12BIT));
}

void test_raw_to_mv_follows_the_supply_not_a_fixed_3v3(void) {
    TEST_ASSERT_EQUAL_UINT32(733u, adc_raw_to_mv(1000u, 3000u, ADC_RES_12BIT));     // 732.6
    TEST_ASSERT_EQUAL_UINT32(3600u, adc_raw_to_mv(4095u, 3600u, ADC_RES_12BIT));
}

void test_raw_to_mv_rounds_to_the_nearest_millivolt(void) {
    TEST_ASSERT_EQUAL_UINT32(1650u, adc_raw_to_mv(2048u, 3300u, ADC_RES_12BIT));          // 1650.4
    TEST_ASSERT_EQUAL_UINT32(1u, adc_raw_to_mv(1u, 3300u, ADC_RES_12BIT));                // 0.806
}

void test_raw_to_mv_scales_by_the_resolution(void) {
    TEST_ASSERT_EQUAL_UINT32(1652u, adc_raw_to_mv(512u, 3300u, ADC_RES_10BIT));         // 1651.8
    TEST_ASSERT_EQUAL_UINT32(1656u, adc_raw_to_mv(128u, 3300u, ADC_RES_8BIT));           // 1656.5
    TEST_ASSERT_EQUAL_UINT32(1676u, adc_raw_to_mv(32u, 3300u, ADC_RES_6BIT));             // 1676.2
}

void test_raw_to_mv_counts_a_value_above_the_full_scale_as_the_full_scale(void) {
    TEST_ASSERT_EQUAL_UINT32(3300u, adc_raw_to_mv(5000u, 3300u, ADC_RES_12BIT));
    TEST_ASSERT_EQUAL_UINT32(3300u, adc_raw_to_mv(0xFFFFFFFFu, 3300u, ADC_RES_12BIT));
}

void test_raw_to_mv_with_a_zero_supply_is_zero(void) {
    TEST_ASSERT_EQUAL_UINT32(0u, adc_raw_to_mv(4095u, 0u, ADC_RES_12BIT));
}

/* ---- adc_vbat_mv ---------------------------------------------------------- */

void test_vbat_is_four_times_what_the_adc_sees_and_rounded_once(void) {
    TEST_ASSERT_EQUAL_UINT32(13200u, adc_vbat_mv(4095u, 3300u, ADC_RES_12BIT));
    TEST_ASSERT_EQUAL_UINT32(3223u, adc_vbat_mv(1000u, 3300u, ADC_RES_12BIT));            // 3223.4, not 4 * 806
}

/* ---- adc_vdda_mv ----------------------------------------------------------- */

void test_vdda_of_a_reading_equal_to_the_factory_value_is_3300(void) {
    uint32_t vdda = 0u;

    TEST_ASSERT_TRUE(adc_vdda_mv(1501u, ADC_RES_12BIT, &realistic, &vdda));

    TEST_ASSERT_EQUAL_UINT32(3300u, vdda);
}

void test_vdda_is_higher_when_the_reference_reads_lower(void) {
    uint32_t vdda = 0u;

    TEST_ASSERT_TRUE(adc_vdda_mv(1652u, ADC_RES_12BIT, &realistic, &vdda));         // 3300 * 1501 / 1652

    TEST_ASSERT_EQUAL_UINT32(2998u, vdda);
}

void test_vdda_takes_a_reading_at_a_lower_resolution_as_its_12_bit_value(void) {
    uint32_t vdda = 0u;

    TEST_ASSERT_TRUE(adc_vdda_mv(413u, ADC_RES_10BIT, &realistic, &vdda));          // 413 * 4 = 1652

    TEST_ASSERT_EQUAL_UINT32(2998u, vdda);
}

void test_vdda_of_a_zero_reading_or_a_zero_factory_value_fails_and_leaves_the_output(void) {
    uint32_t vdda = 7u;
    const Adc_Factory_t empty = {.vrefint_cal = 0u};

    TEST_ASSERT_FALSE(adc_vdda_mv(0u, ADC_RES_12BIT, &realistic, &vdda));
    TEST_ASSERT_FALSE(adc_vdda_mv(1501u, ADC_RES_12BIT, &empty, &vdda));
    TEST_ASSERT_EQUAL_UINT32(7u, vdda);
}

void test_vdda_with_null_pointers_fails(void) {
    uint32_t vdda = 7u;

    TEST_ASSERT_FALSE(adc_vdda_mv(1501u, ADC_RES_12BIT, nullptr, &vdda));
    TEST_ASSERT_FALSE(adc_vdda_mv(1501u, ADC_RES_12BIT, &realistic, nullptr));
}

/* ---- adc_temperature_mdegc ------------------------------------------------- */

void test_temperature_at_the_two_factory_points_is_30_and_110_degrees(void) {
    int32_t t = 0;

    TEST_ASSERT_TRUE(adc_temperature_mdegc(1000u, ADC_RES_12BIT, 3300u, &round_numbers, &t));
    TEST_ASSERT_EQUAL_INT32(30000, t);

    TEST_ASSERT_TRUE(adc_temperature_mdegc(1300u, ADC_RES_12BIT, 3300u, &round_numbers, &t));
    TEST_ASSERT_EQUAL_INT32(110000, t);
}

void test_temperature_halfway_between_the_points_is_70_degrees(void) {
    int32_t t = 0;

    TEST_ASSERT_TRUE(adc_temperature_mdegc(1150u, ADC_RES_12BIT, 3300u, &round_numbers, &t));

    TEST_ASSERT_EQUAL_INT32(70000, t);
}

void test_temperature_rounds_to_the_nearest_millidegree_on_both_sides_of_the_first_point(void) {
    int32_t t = 0;

    TEST_ASSERT_TRUE(adc_temperature_mdegc(1001u, ADC_RES_12BIT, 3300u, &round_numbers, &t));
    TEST_ASSERT_EQUAL_INT32(30267, t);                  // 30.2667

    TEST_ASSERT_TRUE(adc_temperature_mdegc(999u, ADC_RES_12BIT, 3300u, &round_numbers, &t));
    TEST_ASSERT_EQUAL_INT32(29733, t);                   // 29.7333
}

void test_temperature_below_zero_is_negative(void) {
    int32_t t = 0;

    TEST_ASSERT_TRUE(adc_temperature_mdegc(700u, ADC_RES_12BIT, 3300u, &round_numbers, &t));

    TEST_ASSERT_EQUAL_INT32(-50000, t);
}

void test_temperature_is_corrected_for_a_supply_that_is_not_3v3(void) {
    int32_t t = 0;

    // at 3.0 V every reading is 10 % higher: 1150 * 3300 / 3000 = 1265 is the same temperature
    TEST_ASSERT_TRUE(adc_temperature_mdegc(1265u, ADC_RES_12BIT, 3000u, &round_numbers, &t));

    TEST_ASSERT_EQUAL_INT32(70000, t);
}

void test_temperature_with_realistic_factory_values(void) {
    int32_t t = 0;

    TEST_ASSERT_TRUE(adc_temperature_mdegc(959u, ADC_RES_12BIT, 3300u, &realistic, &t));
    TEST_ASSERT_EQUAL_INT32(30000, t);

    TEST_ASSERT_TRUE(adc_temperature_mdegc(1207u, ADC_RES_12BIT, 3300u, &realistic, &t));
    TEST_ASSERT_EQUAL_INT32(110000, t);

    TEST_ASSERT_TRUE(adc_temperature_mdegc(1083u, ADC_RES_12BIT, 3300u, &realistic, &t));
    TEST_ASSERT_EQUAL_INT32(70000, t);
}

void test_temperature_takes_a_reading_at_a_lower_resolution_as_its_12_bit_value(void) {
    int32_t t = 0;

    TEST_ASSERT_TRUE(adc_temperature_mdegc(250u, ADC_RES_10BIT, 3300u, &round_numbers, &t));     // 250 * 4 = 1000

    TEST_ASSERT_EQUAL_INT32(30000, t);
}

void test_temperature_with_factory_points_not_in_rising_order_fails_and_leaves_the_output(void) {
    int32_t t = 1234;
    const Adc_Factory_t equal = {.vrefint_cal = 1501u, .ts_cal1 = 1000u, .ts_cal2 = 1000u};
    const Adc_Factory_t swapped = {.vrefint_cal = 1501u, .ts_cal1 = 1300u, .ts_cal2 = 1000u};

    TEST_ASSERT_FALSE(adc_temperature_mdegc(1100u, ADC_RES_12BIT, 3300u, &equal, &t));
    TEST_ASSERT_FALSE(adc_temperature_mdegc(1100u, ADC_RES_12BIT, 3300u, &swapped, &t));
    TEST_ASSERT_EQUAL_INT32(1234, t);
}

void test_temperature_with_null_pointers_fails(void) {
    int32_t t = 1234;

    TEST_ASSERT_FALSE(adc_temperature_mdegc(1100u, ADC_RES_12BIT, 3300u, nullptr, &t));
    TEST_ASSERT_FALSE(adc_temperature_mdegc(1100u, ADC_RES_12BIT, 3300u, &round_numbers, nullptr));
}

/* ---- adc_temperature_datasheet_mdegc ---------------------------------------- */

void test_datasheet_temperature_is_25_degrees_at_760_mv(void) {
    TEST_ASSERT_EQUAL_INT32(25000, adc_temperature_datasheet_mdegc(760u));
}

void test_datasheet_temperature_rises_0_4_degrees_per_millivolt(void) {
    TEST_ASSERT_EQUAL_INT32(25400, adc_temperature_datasheet_mdegc(761u));
    TEST_ASSERT_EQUAL_INT32(125000, adc_temperature_datasheet_mdegc(1010u));        // 250 mV above, 100 degrees
    TEST_ASSERT_EQUAL_INT32(-75000, adc_temperature_datasheet_mdegc(510u));         // 250 mV below
}

void test_datasheet_temperature_at_0_mv_does_not_wrap(void) {
    TEST_ASSERT_EQUAL_INT32(-279000, adc_temperature_datasheet_mdegc(0u));          // 25 - 760 * 0.4 degrees
}

/* ---- the numbers the datasheet gave ----------------------------------------- */

void test_the_factory_constants_are_the_datasheets(void) {
    TEST_ASSERT_EQUAL_UINT32(3300u, ADC_FACTORY_VDDA_MV);
    TEST_ASSERT_EQUAL_INT32(30000, ADC_TS_CAL1_MDEGC);
    TEST_ASSERT_EQUAL_INT32(110000, ADC_TS_CAL2_MDEGC);
    TEST_ASSERT_EQUAL_HEX32(0x1FFF7A2Au, (uint32_t)ADC_VREFINT_CAL_ADDRESS);
    TEST_ASSERT_EQUAL_HEX32(0x1FFF7A2Cu, (uint32_t)ADC_TS_CAL1_ADDRESS);
    TEST_ASSERT_EQUAL_HEX32(0x1FFF7A2Eu, (uint32_t)ADC_TS_CAL2_ADDRESS);
}

static void run_voltage_tests(void) {
    RUN_TEST(test_raw_to_mv_the_full_scale_is_vdda);
    RUN_TEST(test_raw_to_mv_zero_is_zero);
    RUN_TEST(test_raw_to_mv_follows_the_supply_not_a_fixed_3v3);
    RUN_TEST(test_raw_to_mv_rounds_to_the_nearest_millivolt);
    RUN_TEST(test_raw_to_mv_scales_by_the_resolution);
    RUN_TEST(test_raw_to_mv_counts_a_value_above_the_full_scale_as_the_full_scale);
    RUN_TEST(test_raw_to_mv_with_a_zero_supply_is_zero);
    RUN_TEST(test_vbat_is_four_times_what_the_adc_sees_and_rounded_once);
}

static void run_vdda_and_temperature_tests(void) {
    RUN_TEST(test_vdda_of_a_reading_equal_to_the_factory_value_is_3300);
    RUN_TEST(test_vdda_is_higher_when_the_reference_reads_lower);
    RUN_TEST(test_vdda_takes_a_reading_at_a_lower_resolution_as_its_12_bit_value);
    RUN_TEST(test_vdda_of_a_zero_reading_or_a_zero_factory_value_fails_and_leaves_the_output);
    RUN_TEST(test_vdda_with_null_pointers_fails);
    RUN_TEST(test_temperature_at_the_two_factory_points_is_30_and_110_degrees);
    RUN_TEST(test_temperature_halfway_between_the_points_is_70_degrees);
    RUN_TEST(test_temperature_rounds_to_the_nearest_millidegree_on_both_sides_of_the_first_point);
    RUN_TEST(test_temperature_below_zero_is_negative);
    RUN_TEST(test_temperature_is_corrected_for_a_supply_that_is_not_3v3);
    RUN_TEST(test_temperature_with_realistic_factory_values);
    RUN_TEST(test_temperature_takes_a_reading_at_a_lower_resolution_as_its_12_bit_value);
    RUN_TEST(test_temperature_with_factory_points_not_in_rising_order_fails_and_leaves_the_output);
    RUN_TEST(test_temperature_with_null_pointers_fails);
    RUN_TEST(test_datasheet_temperature_is_25_degrees_at_760_mv);
    RUN_TEST(test_datasheet_temperature_rises_0_4_degrees_per_millivolt);
    RUN_TEST(test_datasheet_temperature_at_0_mv_does_not_wrap);
    RUN_TEST(test_the_factory_constants_are_the_datasheets);
}

int main(void) {
    UNITY_BEGIN();

    run_voltage_tests();
    run_vdda_and_temperature_tests();

    return UNITY_END();
}
