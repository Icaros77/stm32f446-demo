//
// Tests for adc_monitor: one round of the analog side (supply, temperature, potentiometer).
//
// adc_convert and adc_internal_select are replaced by scripted fakes, which say what each channel
// reads and which one fails, and note the order of the calls. adc_units is the real one: every
// expected figure was worked out separately from the code as an exact fraction, with the factory
// values of a real chip (VREFINT_CAL 1501, TS_CAL1 959, TS_CAL2 1207):
//   VDDA = 3300 * 1501 / reference; the temperature runs through (959, 30 degrees) and
//   (1207, 110 degrees) with the reading scaled to 3.3 V; the datasheet one is
//   25 degrees + (sensor mV - 760) * 0.4.

#include <string.h>

#include "unity.h"
#include "adc_monitor.h"

static const Adc_Factory_t realistic = {.vrefint_cal = 1501u, .ts_cal1 = 959u, .ts_cal2 = 1207u};

static Adc_t adc;
static Adc_Monitor_t monitor;

// ---- the scripted adc ----

static uint16_t channel_reads[32];       // what each channel gives
static uint8_t converted[8];             // the channels asked for, in order
static uint32_t countdowns[8];
static uint32_t convert_calls;
static int failing_channel;              // -1: none
static ADC_STATUS convert_failure;
static uint8_t selected_calls;
static uint8_t selected_set;
static Adc_Result_t select_result;

Adc_Result_t __wrap_adc_convert(Adc_t *a, const uint8_t channel, uint16_t *out, const uint32_t countdown) {
    TEST_ASSERT_EQUAL_PTR(&adc, a);
    TEST_ASSERT_TRUE(convert_calls < sizeof converted);
    converted[convert_calls] = channel;
    countdowns[convert_calls] = countdown;
    convert_calls++;

    if ((int)channel == failing_channel) {
        return (Adc_Result_t){.status = convert_failure};
    }

    *out = channel_reads[channel];

    return (Adc_Result_t){.status = ADC_OK};
}

Adc_Result_t __wrap_adc_internal_select(Adc_t *a, const uint8_t channels) {
    TEST_ASSERT_EQUAL_PTR(&adc, a);
    selected_calls++;
    selected_set = channels;
    return select_result;
}

void setUp(void) {
    memset(channel_reads, 0, sizeof channel_reads);
    memset(converted, 0xEE, sizeof converted);
    memset(countdowns, 0, sizeof countdowns);
    convert_calls = 0u;
    failing_channel = -1;
    convert_failure = ADC_ERR_TIMEOUT;
    selected_calls = 0u;
    selected_set = 0xEEu;
    select_result = (Adc_Result_t){.status = ADC_OK};
    adc = (Adc_t){.config = {.resolution = ADC_RES_12BIT}};
    monitor = (Adc_Monitor_t){
        .adc = &adc,
        .config = {.factory = realistic, .potentiometer_channel = 1u, .countdown = 5000u},
        .started_ms = 100u,
    };
}

void tearDown(void) {}

// the nominal round: supply 3300, sensor 971 counts, potentiometer half way
static void script_nominal(void) {
    channel_reads[17] = 1501u;
    channel_reads[18] = 971u;
    channel_reads[1] = 2048u;
}

static Adc_Monitor_Config config_with(const uint8_t channel) {
    return (Adc_Monitor_Config){.factory = realistic, .potentiometer_channel = channel, .countdown = 777u};
}

/* ---- adc_monitor_compute ------------------------------------------------- */

static Adc_Monitor_Result_t compute(
    const uint16_t vrefint, const uint16_t temperature, const uint16_t potentiometer, Adc_Reading_t *out
) {
    const Adc_Monitor_Raw_t raw = {.vrefint = vrefint, .temperature = temperature, .potentiometer = potentiometer};

    return adc_monitor_compute(&raw, ADC_RES_12BIT, &realistic, true, out);
}

void test_compute_at_exactly_3300_mv_supply_gives_the_plain_figures(void) {
    Adc_Reading_t reading;

    TEST_ASSERT_EQUAL(ADC_MONITOR_OK, compute(1501u, 971u, 2048u, &reading).status);

    TEST_ASSERT_EQUAL_UINT32(3300u, reading.vdda_mv);
    TEST_ASSERT_EQUAL_UINT32(1650u, reading.potentiometer_mv);          // 2048 * 3300 / 4095 = 1650.4
    TEST_ASSERT_EQUAL_INT32(33871, reading.temperature_mdegc);          // 30 + 80 * 12 / 248 degrees
    TEST_ASSERT_EQUAL_INT32(33800, reading.temperature_datasheet_mdegc); // sensor 782 mV
}

void test_compute_keeps_the_counts_it_was_given(void) {
    Adc_Reading_t reading;

    TEST_ASSERT_EQUAL(ADC_MONITOR_OK, compute(1501u, 971u, 2048u, &reading).status);

    TEST_ASSERT_EQUAL_UINT16(1501u, reading.raw.vrefint);
    TEST_ASSERT_EQUAL_UINT16(971u, reading.raw.temperature);
    TEST_ASSERT_EQUAL_UINT16(2048u, reading.raw.potentiometer);
}

void test_compute_works_every_figure_out_against_the_measured_supply_not_3300(void) {
    Adc_Reading_t reading;

    TEST_ASSERT_EQUAL(ADC_MONITOR_OK, compute(1550u, 971u, 2048u, &reading).status);

    TEST_ASSERT_EQUAL_UINT32(3196u, reading.vdda_mv);                   // 3300 * 1501 / 1550 = 3195.7
    TEST_ASSERT_EQUAL_UINT32(1598u, reading.potentiometer_mv);          // the same counts, a lower supply
    TEST_ASSERT_EQUAL_INT32(24000, reading.temperature_mdegc);
    TEST_ASSERT_EQUAL_INT32(24200, reading.temperature_datasheet_mdegc);
}

void test_compute_a_higher_supply_than_3300_reads_the_reference_lower(void) {
    Adc_Reading_t reading;

    TEST_ASSERT_EQUAL(ADC_MONITOR_OK, compute(1400u, 900u, 1000u, &reading).status);

    TEST_ASSERT_EQUAL_UINT32(3538u, reading.vdda_mv);
    TEST_ASSERT_EQUAL_UINT32(864u, reading.potentiometer_mv);
    TEST_ASSERT_EQUAL_INT32(31906, reading.temperature_mdegc);
    TEST_ASSERT_EQUAL_INT32(32200, reading.temperature_datasheet_mdegc);
}

void test_compute_the_factory_points_give_back_30_and_110_degrees(void) {
    Adc_Reading_t cold;
    Adc_Reading_t hot;

    TEST_ASSERT_EQUAL(ADC_MONITOR_OK, compute(1501u, 959u, 0u, &cold).status);
    TEST_ASSERT_EQUAL(ADC_MONITOR_OK, compute(1501u, 1207u, 4095u, &hot).status);

    TEST_ASSERT_EQUAL_INT32(30000, cold.temperature_mdegc);
    TEST_ASSERT_EQUAL_UINT32(0u, cold.potentiometer_mv);
    TEST_ASSERT_EQUAL_INT32(110000, hot.temperature_mdegc);
    TEST_ASSERT_EQUAL_UINT32(3300u, hot.potentiometer_mv);              // the full scale is the supply
}

void test_compute_uses_the_resolution_it_is_given(void) {
    const Adc_Monitor_Raw_t raw = {.vrefint = 375u, .temperature = 242u, .potentiometer = 512u};     // 10 bit
    Adc_Reading_t reading;

    TEST_ASSERT_EQUAL(ADC_MONITOR_OK, adc_monitor_compute(&raw, ADC_RES_10BIT, &realistic, true, &reading).status);

    TEST_ASSERT_EQUAL_UINT32(3302u, reading.vdda_mv);
    TEST_ASSERT_EQUAL_UINT32(1653u, reading.potentiometer_mv);          // 512 * 3302 / 1023
    TEST_ASSERT_EQUAL_INT32(33092, reading.temperature_mdegc);
    TEST_ASSERT_EQUAL_INT32(33400, reading.temperature_datasheet_mdegc);
}

void test_compute_without_a_potentiometer_leaves_its_voltage_at_0(void) {
    const Adc_Monitor_Raw_t raw = {.vrefint = 1501u, .temperature = 971u, .potentiometer = 2048u};
    Adc_Reading_t reading;

    TEST_ASSERT_EQUAL(ADC_MONITOR_OK, adc_monitor_compute(&raw, ADC_RES_12BIT, &realistic, false, &reading).status);

    TEST_ASSERT_EQUAL_UINT32(0u, reading.potentiometer_mv);
    TEST_ASSERT_EQUAL_UINT32(3300u, reading.vdda_mv);
}

void test_compute_a_reference_of_0_is_the_reference_error_and_writes_nothing(void) {
    Adc_Reading_t reading;
    memset(&reading, 0xA5, sizeof reading);
    Adc_Reading_t before = reading;

    const Adc_Monitor_Result_t result = compute(0u, 971u, 2048u, &reading);

    TEST_ASSERT_EQUAL(ADC_MONITOR_ERR_REFERENCE, result.status);
    TEST_ASSERT_EQUAL_MEMORY(&before, &reading, sizeof reading);
}

void test_compute_with_factory_values_that_cannot_be_used_is_the_factory_error(void) {
    const Adc_Monitor_Raw_t raw = {.vrefint = 1501u, .temperature = 971u, .potentiometer = 2048u};
    const Adc_Factory_t erased = {.vrefint_cal = 0xFFFFu, .ts_cal1 = 0xFFFFu, .ts_cal2 = 0xFFFFu};
    const Adc_Factory_t no_reference = {.vrefint_cal = 0u, .ts_cal1 = 959u, .ts_cal2 = 1207u};
    const Adc_Factory_t equal_points = {.vrefint_cal = 1501u, .ts_cal1 = 959u, .ts_cal2 = 959u};
    const Adc_Factory_t swapped = {.vrefint_cal = 1501u, .ts_cal1 = 1207u, .ts_cal2 = 959u};
    const Adc_Factory_t *bad[] = {&erased, &no_reference, &equal_points, &swapped};
    Adc_Reading_t reading;

    for (size_t i = 0u; i < sizeof bad / sizeof bad[0]; i++) {
        TEST_ASSERT_EQUAL(ADC_MONITOR_ERR_FACTORY, adc_monitor_compute(&raw, ADC_RES_12BIT, bad[i], true, &reading).status);
    }
}

void test_compute_with_null_fails(void) {
    const Adc_Monitor_Raw_t raw = {.vrefint = 1501u};
    Adc_Reading_t reading;

    TEST_ASSERT_EQUAL(ADC_MONITOR_ERR_NULL, adc_monitor_compute(nullptr, ADC_RES_12BIT, &realistic, true, &reading).status);
    TEST_ASSERT_EQUAL(ADC_MONITOR_ERR_NULL, adc_monitor_compute(&raw, ADC_RES_12BIT, nullptr, true, &reading).status);
    TEST_ASSERT_EQUAL(ADC_MONITOR_ERR_NULL, adc_monitor_compute(&raw, ADC_RES_12BIT, &realistic, true, nullptr).status);
}

/* ---- adc_monitor_init ---------------------------------------------------- */

void test_init_switches_on_the_temperature_sensor_and_the_reference_only(void) {
    Adc_Monitor_t out;
    const Adc_Monitor_Config config = config_with(1u);

    TEST_ASSERT_EQUAL(ADC_MONITOR_OK, adc_monitor_init(&out, &adc, &config, 500u).status);

    TEST_ASSERT_EQUAL_UINT8(1u, selected_calls);
    TEST_ASSERT_EQUAL_UINT8(ADC_INTERNAL_TEMPERATURE | ADC_INTERNAL_VREFINT, selected_set);
}

void test_init_fills_the_monitor_and_remembers_when_it_started(void) {
    Adc_Monitor_t out = {0};
    const Adc_Monitor_Config config = config_with(8u);

    TEST_ASSERT_EQUAL(ADC_MONITOR_OK, adc_monitor_init(&out, &adc, &config, 500u).status);

    TEST_ASSERT_EQUAL_PTR(&adc, out.adc);
    TEST_ASSERT_EQUAL_UINT32(500u, out.started_ms);
    TEST_ASSERT_EQUAL_UINT8(8u, out.config.potentiometer_channel);
    TEST_ASSERT_EQUAL_UINT32(777u, out.config.countdown);
    TEST_ASSERT_EQUAL_UINT16(1501u, out.config.factory.vrefint_cal);
    TEST_ASSERT_EQUAL_UINT16(959u, out.config.factory.ts_cal1);
    TEST_ASSERT_EQUAL_UINT16(1207u, out.config.factory.ts_cal2);
}

void test_init_accepts_every_pin_channel_and_no_potentiometer(void) {
    Adc_Monitor_t out;

    for (uint8_t channel = 0u; channel <= 15u; channel++) {
        const Adc_Monitor_Config config = config_with(channel);
        TEST_ASSERT_EQUAL(ADC_MONITOR_OK, adc_monitor_init(&out, &adc, &config, 0u).status);
    }

    const Adc_Monitor_Config none = config_with(ADC_MONITOR_NO_POTENTIOMETER);
    TEST_ASSERT_EQUAL(ADC_MONITOR_OK, adc_monitor_init(&out, &adc, &none, 0u).status);
}

void test_init_with_a_channel_that_is_not_on_a_pin_fails_and_switches_nothing_on(void) {
    const uint8_t not_on_a_pin[] = {16u, 17u, 18u, 19u, 254u};

    for (size_t i = 0u; i < sizeof not_on_a_pin; i++) {
        Adc_Monitor_t out;
        memset(&out, 0xA5, sizeof out);
        Adc_Monitor_t before = out;
        const Adc_Monitor_Config config = config_with(not_on_a_pin[i]);

        const Adc_Monitor_Result_t result = adc_monitor_init(&out, &adc, &config, 0u);

        TEST_ASSERT_EQUAL(ADC_MONITOR_ERR_CONFIG, result.status);
        TEST_ASSERT_EQUAL_UINT32(not_on_a_pin[i], result.code);
        TEST_ASSERT_EQUAL_MEMORY(&before, &out, sizeof out);
    }

    TEST_ASSERT_EQUAL_UINT8(0u, selected_calls);
}

void test_init_with_unusable_factory_values_fails_and_switches_nothing_on(void) {
    Adc_Monitor_Config config = config_with(1u);
    config.factory = (Adc_Factory_t){.vrefint_cal = 0xFFFFu, .ts_cal1 = 0xFFFFu, .ts_cal2 = 0xFFFFu};
    Adc_Monitor_t out;
    memset(&out, 0xA5, sizeof out);
    Adc_Monitor_t before = out;

    TEST_ASSERT_EQUAL(ADC_MONITOR_ERR_FACTORY, adc_monitor_init(&out, &adc, &config, 0u).status);

    TEST_ASSERT_EQUAL_UINT8(0u, selected_calls);
    TEST_ASSERT_EQUAL_MEMORY(&before, &out, sizeof out);
}

void test_init_when_the_adc_refuses_the_switch_carries_its_status_and_writes_nothing(void) {
    const Adc_Monitor_Config config = config_with(1u);
    Adc_Monitor_t out;
    memset(&out, 0xA5, sizeof out);
    Adc_Monitor_t before = out;
    select_result = (Adc_Result_t){.status = ADC_ERR_CONFIG};

    const Adc_Monitor_Result_t result = adc_monitor_init(&out, &adc, &config, 0u);

    TEST_ASSERT_EQUAL(ADC_MONITOR_ERR_ADC, result.status);
    TEST_ASSERT_EQUAL_UINT32(ADC_ERR_CONFIG, result.code);
    TEST_ASSERT_EQUAL_MEMORY(&before, &out, sizeof out);
}

void test_init_with_null_fails(void) {
    Adc_Monitor_t out;
    const Adc_Monitor_Config config = config_with(1u);

    TEST_ASSERT_EQUAL(ADC_MONITOR_ERR_NULL, adc_monitor_init(nullptr, &adc, &config, 0u).status);
    TEST_ASSERT_EQUAL(ADC_MONITOR_ERR_NULL, adc_monitor_init(&out, nullptr, &config, 0u).status);
    TEST_ASSERT_EQUAL(ADC_MONITOR_ERR_NULL, adc_monitor_init(&out, &adc, nullptr, 0u).status);
    TEST_ASSERT_EQUAL_UINT8(0u, selected_calls);
}

/* ---- adc_monitor_measure ------------------------------------------------- */

void test_measure_converts_the_reference_then_the_sensor_then_the_potentiometer_and_works_them_out(void) {
    Adc_Reading_t reading;
    script_nominal();

    TEST_ASSERT_EQUAL(ADC_MONITOR_OK, adc_monitor_measure(&monitor, 200u, &reading).status);

    TEST_ASSERT_EQUAL_UINT32(3u, convert_calls);
    TEST_ASSERT_EQUAL_UINT8(17u, converted[0]);
    TEST_ASSERT_EQUAL_UINT8(18u, converted[1]);
    TEST_ASSERT_EQUAL_UINT8(1u, converted[2]);
    TEST_ASSERT_EQUAL_UINT32(3300u, reading.vdda_mv);
    TEST_ASSERT_EQUAL_UINT32(1650u, reading.potentiometer_mv);
    TEST_ASSERT_EQUAL_INT32(33871, reading.temperature_mdegc);
    TEST_ASSERT_EQUAL_INT32(33800, reading.temperature_datasheet_mdegc);
}

void test_measure_gives_each_conversion_the_configured_countdown(void) {
    Adc_Reading_t reading;
    script_nominal();

    TEST_ASSERT_EQUAL(ADC_MONITOR_OK, adc_monitor_measure(&monitor, 200u, &reading).status);

    TEST_ASSERT_EQUAL_UINT32(5000u, countdowns[0]);
    TEST_ASSERT_EQUAL_UINT32(5000u, countdowns[1]);
    TEST_ASSERT_EQUAL_UINT32(5000u, countdowns[2]);
}

void test_measure_asks_for_the_channel_the_config_names(void) {
    Adc_Reading_t reading;
    monitor.config.potentiometer_channel = 9u;
    script_nominal();
    channel_reads[9] = 4095u;

    TEST_ASSERT_EQUAL(ADC_MONITOR_OK, adc_monitor_measure(&monitor, 200u, &reading).status);

    TEST_ASSERT_EQUAL_UINT8(9u, converted[2]);
    TEST_ASSERT_EQUAL_UINT32(3300u, reading.potentiometer_mv);
}

void test_measure_without_a_potentiometer_converts_only_the_internal_channels(void) {
    Adc_Reading_t reading;
    monitor.config.potentiometer_channel = ADC_MONITOR_NO_POTENTIOMETER;
    script_nominal();

    TEST_ASSERT_EQUAL(ADC_MONITOR_OK, adc_monitor_measure(&monitor, 200u, &reading).status);

    TEST_ASSERT_EQUAL_UINT32(2u, convert_calls);
    TEST_ASSERT_EQUAL_UINT32(0u, reading.potentiometer_mv);
}

void test_measure_uses_the_resolution_of_the_adc(void) {
    Adc_Reading_t reading;
    adc.config.resolution = ADC_RES_10BIT;
    channel_reads[17] = 375u;
    channel_reads[18] = 242u;
    channel_reads[1] = 512u;

    TEST_ASSERT_EQUAL(ADC_MONITOR_OK, adc_monitor_measure(&monitor, 200u, &reading).status);

    TEST_ASSERT_EQUAL_UINT32(3302u, reading.vdda_mv);
    TEST_ASSERT_EQUAL_UINT32(1653u, reading.potentiometer_mv);
    TEST_ASSERT_EQUAL_INT32(33092, reading.temperature_mdegc);
}

void test_measure_before_the_startup_time_has_passed_converts_nothing_and_writes_nothing(void) {
    Adc_Reading_t reading;
    memset(&reading, 0xA5, sizeof reading);
    Adc_Reading_t before = reading;
    script_nominal();

    const Adc_Monitor_Result_t same_tick = adc_monitor_measure(&monitor, 100u, &reading);
    const Adc_Monitor_Result_t next_tick = adc_monitor_measure(&monitor, 101u, &reading);

    TEST_ASSERT_EQUAL(ADC_MONITOR_ERR_NOT_READY, same_tick.status);
    TEST_ASSERT_EQUAL_UINT32(0u, same_tick.code);
    TEST_ASSERT_EQUAL(ADC_MONITOR_ERR_NOT_READY, next_tick.status);
    TEST_ASSERT_EQUAL_UINT32(1u, next_tick.code);
    TEST_ASSERT_EQUAL_UINT32(0u, convert_calls);
    TEST_ASSERT_EQUAL_MEMORY(&before, &reading, sizeof reading);
}

void test_measure_two_milliseconds_after_the_init_is_ready(void) {
    Adc_Reading_t reading;
    script_nominal();

    TEST_ASSERT_EQUAL(ADC_MONITOR_OK, adc_monitor_measure(&monitor, 102u, &reading).status);
}

void test_measure_is_ready_across_the_wrap_of_the_millisecond_counter(void) {
    Adc_Reading_t reading;
    monitor.started_ms = 0xFFFFFFFFu;
    script_nominal();

    TEST_ASSERT_EQUAL(ADC_MONITOR_ERR_NOT_READY, adc_monitor_measure(&monitor, 0u, &reading).status);
    TEST_ASSERT_EQUAL(ADC_MONITOR_OK, adc_monitor_measure(&monitor, 1u, &reading).status);
}

void test_measure_when_a_conversion_fails_carries_the_status_stops_there_and_writes_nothing(void) {
    const uint8_t order[3] = {17u, 18u, 1u};

    for (uint32_t failing = 0u; failing < 3u; failing++) {
        Adc_Reading_t reading;
        memset(&reading, 0xA5, sizeof reading);
        Adc_Reading_t before = reading;
        script_nominal();
        convert_calls = 0u;
        failing_channel = order[failing];
        convert_failure = ADC_ERR_OVERRUN;

        const Adc_Monitor_Result_t result = adc_monitor_measure(&monitor, 200u, &reading);

        TEST_ASSERT_EQUAL(ADC_MONITOR_ERR_ADC, result.status);
        TEST_ASSERT_EQUAL_UINT32(ADC_ERR_OVERRUN, result.code);
        TEST_ASSERT_EQUAL_UINT32(failing + 1u, convert_calls);              // the ones after it were not tried
        TEST_ASSERT_EQUAL_MEMORY(&before, &reading, sizeof reading);
    }
}

void test_measure_with_a_reference_reading_of_0_is_the_reference_error(void) {
    Adc_Reading_t reading;
    script_nominal();
    channel_reads[17] = 0u;

    TEST_ASSERT_EQUAL(ADC_MONITOR_ERR_REFERENCE, adc_monitor_measure(&monitor, 200u, &reading).status);
}

void test_measure_with_null_fails_and_converts_nothing(void) {
    Adc_Reading_t reading;
    Adc_Monitor_t without_adc = monitor;
    without_adc.adc = nullptr;

    TEST_ASSERT_EQUAL(ADC_MONITOR_ERR_NULL, adc_monitor_measure(nullptr, 200u, &reading).status);
    TEST_ASSERT_EQUAL(ADC_MONITOR_ERR_NULL, adc_monitor_measure(&monitor, 200u, nullptr).status);
    TEST_ASSERT_EQUAL(ADC_MONITOR_ERR_NULL, adc_monitor_measure(&without_adc, 200u, &reading).status);
    TEST_ASSERT_EQUAL_UINT32(0u, convert_calls);
}

/* ---- adc_monitor_format_line --------------------------------------------- */

static const Adc_Reading_t nominal_reading = {
    .vdda_mv = 3300u, .potentiometer_mv = 1650u, .temperature_mdegc = 33871, .temperature_datasheet_mdegc = 33800,
};

void test_format_line_has_the_four_figures_and_ends_with_a_newline(void) {
    char buf[64];

    const size_t len = adc_monitor_format_line(&nominal_reading, buf, sizeof buf);

    TEST_ASSERT_EQUAL_UINT32(strlen("vdda=3300 pot=1650 temp=33871 temp_ds=33800\n"), len);
    TEST_ASSERT_EQUAL_MEMORY("vdda=3300 pot=1650 temp=33871 temp_ds=33800\n", buf, len);
}

void test_format_line_writes_a_negative_temperature_with_its_sign(void) {
    char buf[64];
    Adc_Reading_t reading = nominal_reading;
    reading.temperature_mdegc = -5250;
    reading.temperature_datasheet_mdegc = -400;

    const size_t len = adc_monitor_format_line(&reading, buf, sizeof buf);

    TEST_ASSERT_EQUAL_UINT32(strlen("vdda=3300 pot=1650 temp=-5250 temp_ds=-400\n"), len);
    TEST_ASSERT_EQUAL_MEMORY("vdda=3300 pot=1650 temp=-5250 temp_ds=-400\n", buf, len);
}

void test_format_line_writes_zeros(void) {
    char buf[64];
    const Adc_Reading_t reading = {0};

    const size_t len = adc_monitor_format_line(&reading, buf, sizeof buf);

    TEST_ASSERT_EQUAL_MEMORY("vdda=0 pot=0 temp=0 temp_ds=0\n", buf, len);
}

void test_format_line_that_just_fits_is_written_and_one_byte_less_is_not(void) {
    const size_t needed = strlen("vdda=3300 pot=1650 temp=33871 temp_ds=33800\n");
    char buf[64];

    TEST_ASSERT_EQUAL_UINT32(needed, adc_monitor_format_line(&nominal_reading, buf, needed));
    TEST_ASSERT_EQUAL_UINT32(0u, adc_monitor_format_line(&nominal_reading, buf, needed - 1u));
    TEST_ASSERT_EQUAL_UINT32(0u, adc_monitor_format_line(&nominal_reading, buf, 0u));
}

void test_format_line_never_writes_past_the_capacity(void) {
    const size_t needed = strlen("vdda=3300 pot=1650 temp=33871 temp_ds=33800\n");

    for (size_t cap = 0u; cap < needed; cap++) {
        char buf[64];
        memset(buf, 0x5A, sizeof buf);

        TEST_ASSERT_EQUAL_UINT32(0u, adc_monitor_format_line(&nominal_reading, buf, cap));

        for (size_t i = cap; i < sizeof buf; i++) {
            TEST_ASSERT_EQUAL_HEX8(0x5A, (uint8_t)buf[i]);
        }
    }
}

void test_format_line_with_null_returns_0(void) {
    char buf[64];

    TEST_ASSERT_EQUAL_UINT32(0u, adc_monitor_format_line(nullptr, buf, sizeof buf));
    TEST_ASSERT_EQUAL_UINT32(0u, adc_monitor_format_line(&nominal_reading, nullptr, sizeof buf));
}

/* ---- the run ------------------------------------------------------------- */

static void run_compute_tests(void) {
    RUN_TEST(test_compute_at_exactly_3300_mv_supply_gives_the_plain_figures);
    RUN_TEST(test_compute_keeps_the_counts_it_was_given);
    RUN_TEST(test_compute_works_every_figure_out_against_the_measured_supply_not_3300);
    RUN_TEST(test_compute_a_higher_supply_than_3300_reads_the_reference_lower);
    RUN_TEST(test_compute_the_factory_points_give_back_30_and_110_degrees);
    RUN_TEST(test_compute_uses_the_resolution_it_is_given);
    RUN_TEST(test_compute_without_a_potentiometer_leaves_its_voltage_at_0);
    RUN_TEST(test_compute_a_reference_of_0_is_the_reference_error_and_writes_nothing);
    RUN_TEST(test_compute_with_factory_values_that_cannot_be_used_is_the_factory_error);
    RUN_TEST(test_compute_with_null_fails);
}

static void run_init_tests(void) {
    RUN_TEST(test_init_switches_on_the_temperature_sensor_and_the_reference_only);
    RUN_TEST(test_init_fills_the_monitor_and_remembers_when_it_started);
    RUN_TEST(test_init_accepts_every_pin_channel_and_no_potentiometer);
    RUN_TEST(test_init_with_a_channel_that_is_not_on_a_pin_fails_and_switches_nothing_on);
    RUN_TEST(test_init_with_unusable_factory_values_fails_and_switches_nothing_on);
    RUN_TEST(test_init_when_the_adc_refuses_the_switch_carries_its_status_and_writes_nothing);
    RUN_TEST(test_init_with_null_fails);
}

static void run_measure_tests(void) {
    RUN_TEST(test_measure_converts_the_reference_then_the_sensor_then_the_potentiometer_and_works_them_out);
    RUN_TEST(test_measure_gives_each_conversion_the_configured_countdown);
    RUN_TEST(test_measure_asks_for_the_channel_the_config_names);
    RUN_TEST(test_measure_without_a_potentiometer_converts_only_the_internal_channels);
    RUN_TEST(test_measure_uses_the_resolution_of_the_adc);
    RUN_TEST(test_measure_before_the_startup_time_has_passed_converts_nothing_and_writes_nothing);
    RUN_TEST(test_measure_two_milliseconds_after_the_init_is_ready);
    RUN_TEST(test_measure_is_ready_across_the_wrap_of_the_millisecond_counter);
    RUN_TEST(test_measure_when_a_conversion_fails_carries_the_status_stops_there_and_writes_nothing);
    RUN_TEST(test_measure_with_a_reference_reading_of_0_is_the_reference_error);
    RUN_TEST(test_measure_with_null_fails_and_converts_nothing);
}

static void run_format_tests(void) {
    RUN_TEST(test_format_line_has_the_four_figures_and_ends_with_a_newline);
    RUN_TEST(test_format_line_writes_a_negative_temperature_with_its_sign);
    RUN_TEST(test_format_line_writes_zeros);
    RUN_TEST(test_format_line_that_just_fits_is_written_and_one_byte_less_is_not);
    RUN_TEST(test_format_line_never_writes_past_the_capacity);
    RUN_TEST(test_format_line_with_null_returns_0);
}

int main(void) {
    UNITY_BEGIN();
    run_compute_tests();
    run_init_tests();
    run_measure_tests();
    run_format_tests();
    return UNITY_END();
}
