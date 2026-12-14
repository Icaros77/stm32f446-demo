//
// Tests for the adc driver: one ADC and the block the three share.
//
// The "hardware" is a fake ADC_TypeDef and a fake ADC_Common_TypeDef. adc_convert waits for the end
// of the conversion, which a fake register cannot do by itself, so common_wait_for is replaced
// (--wrap) by a scripted fake: it records what it was asked to wait for and the registers at that
// moment (the order is the point: sequence, then start, then wait), and answers as the test says.
//
// Every expected value is worked out by hand from the reference manual (RM0390), not taken from
// the driver:
//   SR   : EOC bit 1 (0x02), OVR bit 5 (0x20)
//   CR1  : RES bits 25:24 (12 bit 0, 10 bit 0x01000000, 8 bit 0x02000000, 6 bit 0x03000000)
//   CR2  : ADON bit 0 (0x1), CONT bit 1 (0x2), DMA bit 8 (0x100), ALIGN bit 11 (0x800),
//          SWSTART bit 30 (0x40000000)
//   SMPR2: channels 0..9, three bits each from bit 0; SMPR1: channels 10..18 from bit 0
//   SQR3 : conversions 1..6, SQR2: 7..12, SQR1: 13..16, five bits each from bit 0; SQR1 bits
//          23:20 are the length minus one
//   CCR  : ADCPRE bits 17:16 (/2 0, /4 0x00010000, /6 0x00020000, /8 0x00030000),
//          VBATE bit 22 (0x00400000), TSVREFE bit 23 (0x00800000)

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "adc.h"

#define SR_EOC  0x02u
#define SR_OVR  0x20u
#define CR2_ADON    0x00000001u
#define CR2_SWSTART 0x40000000u
#define CCR_VBATE   0x00400000u
#define CCR_TSVREFE 0x00800000u

#define APB2_HZ 90000000u

static ADC_TypeDef regs;
static ADC_Common_TypeDef common;
static Adc_t adc;

// ---- the scripted wait ----

static bool wait_result;
static uint32_t wait_calls;
static const volatile uint32_t *wait_reg;
static uint32_t wait_mask;
static uint32_t wait_value;
static uint32_t wait_countdown;
static uint32_t cr2_when_waited;
static uint32_t sqr3_when_waited;
static uint32_t sqr1_when_waited;
static uint32_t sr_after_wait;          // what SR reads once the "conversion" is over
static uint32_t dr_after_wait;

bool __wrap_common_wait_for(
    const volatile uint32_t *reg, const uint32_t mask, const uint32_t value, const uint32_t countdown
) {
    wait_calls++;
    wait_reg = reg;
    wait_mask = mask;
    wait_value = value;
    wait_countdown = countdown;
    cr2_when_waited = regs.CR2;
    sqr3_when_waited = regs.SQR3;
    sqr1_when_waited = regs.SQR1;
    regs.SR = sr_after_wait;
    regs.DR = dr_after_wait;
    return wait_result;
}

void setUp(void) {
    memset(&regs, 0, sizeof regs);
    memset(&common, 0, sizeof common);
    adc = (Adc_t){.regs = &regs, .common = &common, .pclk2_hz = APB2_HZ};
    wait_result = true;
    wait_calls = 0u;
    wait_reg = nullptr;
    wait_mask = wait_value = wait_countdown = 0u;
    cr2_when_waited = sqr3_when_waited = sqr1_when_waited = 0u;
    sr_after_wait = SR_EOC;
    dr_after_wait = 0u;
}

void tearDown(void) {}

static Adc_Result_t init_adc(const ADC_RESOLUTION resolution) {
    const Adc_Config config = {.resolution = resolution};

    return adc_init(&adc, &regs, &common, &config, APB2_HZ);
}

/* ---- adc_clock_hz and adc_common_init ----------------------------------- */

void test_clock_is_the_apb2_clock_divided_by_2_4_6_or_8(void) {
    TEST_ASSERT_EQUAL_UINT32(45000000u, adc_clock_hz(APB2_HZ, ADC_PRESCALER_DIV2));
    TEST_ASSERT_EQUAL_UINT32(22500000u, adc_clock_hz(APB2_HZ, ADC_PRESCALER_DIV4));
    TEST_ASSERT_EQUAL_UINT32(15000000u, adc_clock_hz(APB2_HZ, ADC_PRESCALER_DIV6));
    TEST_ASSERT_EQUAL_UINT32(11250000u, adc_clock_hz(APB2_HZ, ADC_PRESCALER_DIV8));
}

void test_common_init_divides_by_4_at_90_mhz_and_writes_the_field(void) {
    const Adc_Result_t result = adc_common_init(&common, ADC_PRESCALER_DIV4, APB2_HZ);

    TEST_ASSERT_EQUAL(ADC_OK, result.status);
    TEST_ASSERT_EQUAL(ADC_OP_COMMON_INIT, result.operation);
    TEST_ASSERT_EQUAL_HEX32(0x00010000u, common.CCR);
}

void test_common_init_writes_each_divider_to_bits_17_16(void) {
    TEST_ASSERT_EQUAL(ADC_OK, adc_common_init(&common, ADC_PRESCALER_DIV6, APB2_HZ).status);
    TEST_ASSERT_EQUAL_HEX32(0x00020000u, common.CCR);

    TEST_ASSERT_EQUAL(ADC_OK, adc_common_init(&common, ADC_PRESCALER_DIV8, APB2_HZ).status);
    TEST_ASSERT_EQUAL_HEX32(0x00030000u, common.CCR);

    TEST_ASSERT_EQUAL(ADC_OK, adc_common_init(&common, ADC_PRESCALER_DIV2, 60000000u).status);
    TEST_ASSERT_EQUAL_HEX32(0x00000000u, common.CCR);       // 30 MHz is allowed
}

void test_common_init_refuses_a_divider_that_would_pass_36_mhz_and_writes_nothing(void) {
    common.CCR = 0x00030000u;

    const Adc_Result_t result = adc_common_init(&common, ADC_PRESCALER_DIV2, APB2_HZ);     // 45 MHz

    TEST_ASSERT_EQUAL(ADC_ERR_CONFIG, result.status);
    TEST_ASSERT_EQUAL(ADC_OP_COMMON_INIT, result.operation);
    TEST_ASSERT_EQUAL_UINT32(45000000u, result.code);
    TEST_ASSERT_NOT_EQUAL_UINT32(0u, result.line);
    TEST_ASSERT_EQUAL_HEX32(0x00030000u, common.CCR);
}

void test_common_init_allows_exactly_36_mhz(void) {
    TEST_ASSERT_EQUAL(ADC_OK, adc_common_init(&common, ADC_PRESCALER_DIV2, 72000000u).status);
    TEST_ASSERT_EQUAL(ADC_ERR_CONFIG, adc_common_init(&common, ADC_PRESCALER_DIV2, 72000002u).status);
}

void test_common_init_keeps_the_other_ccr_bits_and_replaces_the_old_divider(void) {
    common.CCR = CCR_TSVREFE | 0x00030000u;

    TEST_ASSERT_EQUAL(ADC_OK, adc_common_init(&common, ADC_PRESCALER_DIV4, APB2_HZ).status);

    TEST_ASSERT_EQUAL_HEX32(CCR_TSVREFE | 0x00010000u, common.CCR);
}

void test_common_init_writes_only_ccr(void) {
    ADC_Common_TypeDef untouched = {0};

    TEST_ASSERT_EQUAL(ADC_OK, adc_common_init(&common, ADC_PRESCALER_DIV4, APB2_HZ).status);
    common.CCR = 0u;

    TEST_ASSERT_EQUAL_MEMORY(&untouched, &common, sizeof common);
}

void test_common_init_with_null_or_a_divider_that_does_not_exist_fails(void) {
    TEST_ASSERT_EQUAL(ADC_ERR_NULL, adc_common_init(nullptr, ADC_PRESCALER_DIV4, APB2_HZ).status);
    TEST_ASSERT_EQUAL(ADC_ERR_CONFIG, adc_common_init(&common, (ADC_PRESCALER)4, APB2_HZ).status);
    TEST_ASSERT_EQUAL_HEX32(0u, common.CCR);
}

/* ---- adc_internal_select ------------------------------------------------ */

void test_internal_select_temperature_sets_the_shared_tsvrefe_switch(void) {
    const Adc_Result_t result = adc_internal_select(&adc, ADC_INTERNAL_TEMPERATURE);

    TEST_ASSERT_EQUAL(ADC_OK, result.status);
    TEST_ASSERT_EQUAL(ADC_OP_INTERNAL, result.operation);
    TEST_ASSERT_EQUAL_HEX32(CCR_TSVREFE, common.CCR);
}

void test_internal_select_vrefint_sets_the_same_switch(void) {
    TEST_ASSERT_EQUAL(ADC_OK, adc_internal_select(&adc, ADC_INTERNAL_VREFINT).status);

    TEST_ASSERT_EQUAL_HEX32(CCR_TSVREFE, common.CCR);
}

void test_internal_select_temperature_and_vrefint_together_need_only_that_switch(void) {
    TEST_ASSERT_EQUAL(ADC_OK, adc_internal_select(&adc, ADC_INTERNAL_TEMPERATURE | ADC_INTERNAL_VREFINT).status);

    TEST_ASSERT_EQUAL_HEX32(CCR_TSVREFE, common.CCR);
}

void test_internal_select_vbat_sets_vbate(void) {
    TEST_ASSERT_EQUAL(ADC_OK, adc_internal_select(&adc, ADC_INTERNAL_VBAT).status);

    TEST_ASSERT_EQUAL_HEX32(CCR_VBATE, common.CCR);
}

void test_internal_select_vbat_with_vrefint_sets_both_switches(void) {
    TEST_ASSERT_EQUAL(ADC_OK, adc_internal_select(&adc, ADC_INTERNAL_VBAT | ADC_INTERNAL_VREFINT).status);

    TEST_ASSERT_EQUAL_HEX32(CCR_VBATE | CCR_TSVREFE, common.CCR);
}

void test_internal_select_refuses_temperature_with_vbat_because_both_are_channel_18(void) {
    common.CCR = CCR_TSVREFE;

    const Adc_Result_t result = adc_internal_select(&adc, ADC_INTERNAL_TEMPERATURE | ADC_INTERNAL_VBAT);

    TEST_ASSERT_EQUAL(ADC_ERR_CONFIG, result.status);
    TEST_ASSERT_EQUAL_UINT32(ADC_INTERNAL_TEMPERATURE | ADC_INTERNAL_VBAT, result.code);
    TEST_ASSERT_NOT_EQUAL_UINT32(0u, result.line);
    TEST_ASSERT_EQUAL_HEX32(CCR_TSVREFE, common.CCR);               // nothing written
}

void test_internal_select_switches_off_what_is_not_asked_for(void) {
    common.CCR = CCR_TSVREFE;

    TEST_ASSERT_EQUAL(ADC_OK, adc_internal_select(&adc, ADC_INTERNAL_VBAT).status);

    TEST_ASSERT_EQUAL_HEX32(CCR_VBATE, common.CCR);                 // the temperature sensor is off now
}

void test_internal_select_none_switches_both_off(void) {
    common.CCR = CCR_TSVREFE | CCR_VBATE;

    TEST_ASSERT_EQUAL(ADC_OK, adc_internal_select(&adc, ADC_INTERNAL_NONE).status);

    TEST_ASSERT_EQUAL_HEX32(0u, common.CCR);
}

void test_internal_select_keeps_the_divider(void) {
    common.CCR = 0x00010000u;

    TEST_ASSERT_EQUAL(ADC_OK, adc_internal_select(&adc, ADC_INTERNAL_TEMPERATURE).status);

    TEST_ASSERT_EQUAL_HEX32(0x00810000u, common.CCR);
}

void test_internal_select_with_a_bit_that_is_no_channel_fails_and_writes_nothing(void) {
    TEST_ASSERT_EQUAL(ADC_ERR_CONFIG, adc_internal_select(&adc, 0x08u).status);
    TEST_ASSERT_EQUAL(ADC_ERR_CONFIG, adc_internal_select(&adc, 0x80u | ADC_INTERNAL_VBAT).status);
    TEST_ASSERT_EQUAL_HEX32(0u, common.CCR);
}

void test_internal_select_with_null_or_a_handle_without_the_shared_block_fails(void) {
    Adc_t without_common = {.regs = &regs};

    TEST_ASSERT_EQUAL(ADC_ERR_NULL, adc_internal_select(nullptr, ADC_INTERNAL_VBAT).status);
    TEST_ASSERT_EQUAL(ADC_ERR_NULL, adc_internal_select(&without_common, ADC_INTERNAL_VBAT).status);
}

/* ---- adc_sample_time_for ------------------------------------------------ */

void test_sample_time_for_the_temperature_sensor_at_22_5_mhz_is_480_cycles(void) {
    ADC_SAMPLE_TIME time = ADC_SAMPLE_3_CYCLES;

    // 10 us at 22.5 MHz is 225 cycles: only 480 is long enough (144 cycles is 6.4 us)
    TEST_ASSERT_EQUAL(ADC_OK, adc_sample_time_for(ADC_MIN_SAMPLE_NS_TEMPERATURE, 22500000u, &time).status);
    TEST_ASSERT_EQUAL(ADC_SAMPLE_480_CYCLES, time);
}

void test_sample_time_for_vbat_at_22_5_mhz_is_144_cycles_because_112_falls_just_short(void) {
    ADC_SAMPLE_TIME time = ADC_SAMPLE_3_CYCLES;

    // 5 us at 22.5 MHz is 112.5 cycles, 112 cycles is 4.98 us
    TEST_ASSERT_EQUAL(ADC_OK, adc_sample_time_for(ADC_MIN_SAMPLE_NS_VBAT, 22500000u, &time).status);
    TEST_ASSERT_EQUAL(ADC_SAMPLE_144_CYCLES, time);
}

void test_sample_time_for_takes_the_smallest_setting_that_is_long_enough(void) {
    ADC_SAMPLE_TIME time = ADC_SAMPLE_480_CYCLES;

    TEST_ASSERT_EQUAL(ADC_OK, adc_sample_time_for(0u, 22500000u, &time).status);
    TEST_ASSERT_EQUAL(ADC_SAMPLE_3_CYCLES, time);

    // 100 ns at 30 MHz is exactly 3 cycles
    TEST_ASSERT_EQUAL(ADC_OK, adc_sample_time_for(100u, 30000000u, &time).status);
    TEST_ASSERT_EQUAL(ADC_SAMPLE_3_CYCLES, time);

    // 1 us at 15 MHz is exactly 15 cycles
    TEST_ASSERT_EQUAL(ADC_OK, adc_sample_time_for(1000u, 15000000u, &time).status);
    TEST_ASSERT_EQUAL(ADC_SAMPLE_15_CYCLES, time);
}

void test_sample_time_for_rounds_the_needed_cycles_up(void) {
    ADC_SAMPLE_TIME time = ADC_SAMPLE_3_CYCLES;

    // 134 ns at 22.5 MHz is 3.015 cycles: 3 would be too short
    TEST_ASSERT_EQUAL(ADC_OK, adc_sample_time_for(134u, 22500000u, &time).status);
    TEST_ASSERT_EQUAL(ADC_SAMPLE_15_CYCLES, time);
}

void test_sample_time_for_480_cycles_is_the_limit_and_beyond_it_fails_with_the_cycles_needed(void) {
    ADC_SAMPLE_TIME time = ADC_SAMPLE_3_CYCLES;

    // 16 us at 30 MHz is exactly 480 cycles
    TEST_ASSERT_EQUAL(ADC_OK, adc_sample_time_for(16000u, 30000000u, &time).status);
    TEST_ASSERT_EQUAL(ADC_SAMPLE_480_CYCLES, time);

    time = ADC_SAMPLE_56_CYCLES;
    const Adc_Result_t result = adc_sample_time_for(16001u, 30000000u, &time);      // 480.03 cycles

    TEST_ASSERT_EQUAL(ADC_ERR_CONFIG, result.status);
    TEST_ASSERT_EQUAL_UINT32(481u, result.code);
    TEST_ASSERT_EQUAL(ADC_SAMPLE_56_CYCLES, time);                                  // not written
}

void test_sample_time_for_does_not_overflow_with_long_times_and_fast_clocks(void) {
    ADC_SAMPLE_TIME time = ADC_SAMPLE_3_CYCLES;

    // 4 s at 36 MHz is 144e6 cycles: a 32-bit product would wrap
    TEST_ASSERT_EQUAL(ADC_ERR_CONFIG, adc_sample_time_for(4000000000u, 36000000u, &time).status);
}

void test_sample_time_for_with_null_or_a_zero_clock_fails(void) {
    ADC_SAMPLE_TIME time = ADC_SAMPLE_3_CYCLES;

    TEST_ASSERT_EQUAL(ADC_ERR_NULL, adc_sample_time_for(1000u, 22500000u, nullptr).status);
    TEST_ASSERT_EQUAL(ADC_ERR_NULL, adc_sample_time_for(1000u, 0u, &time).status);
}

/* ---- adc_init ----------------------------------------------------------- */

void test_init_powers_the_adc_on_in_single_conversion_mode(void) {
    const Adc_Result_t result = init_adc(ADC_RES_12BIT);

    TEST_ASSERT_EQUAL(ADC_OK, result.status);
    TEST_ASSERT_EQUAL(ADC_OP_INIT, result.operation);
    TEST_ASSERT_EQUAL_HEX32(0x00000000u, regs.CR1);
    TEST_ASSERT_EQUAL_HEX32(CR2_ADON, regs.CR2);
}

void test_init_writes_each_resolution_to_bits_25_24_of_cr1(void) {
    TEST_ASSERT_EQUAL(ADC_OK, init_adc(ADC_RES_10BIT).status);
    TEST_ASSERT_EQUAL_HEX32(0x01000000u, regs.CR1);

    TEST_ASSERT_EQUAL(ADC_OK, init_adc(ADC_RES_8BIT).status);
    TEST_ASSERT_EQUAL_HEX32(0x02000000u, regs.CR1);

    TEST_ASSERT_EQUAL(ADC_OK, init_adc(ADC_RES_6BIT).status);
    TEST_ASSERT_EQUAL_HEX32(0x03000000u, regs.CR1);
}

void test_init_writes_cr1_and_cr2_whole_so_no_mode_of_before_survives(void) {
    regs.CR1 = 0xFFFFFFFFu;                 // scan, interrupts, watchdog ...
    regs.CR2 = 0xFFFFFFFFu;                 // continuous, dma, left alignment ...

    TEST_ASSERT_EQUAL(ADC_OK, init_adc(ADC_RES_8BIT).status);

    TEST_ASSERT_EQUAL_HEX32(0x02000000u, regs.CR1);
    TEST_ASSERT_EQUAL_HEX32(CR2_ADON, regs.CR2);
}

void test_init_leaves_the_sample_time_and_sequence_registers_alone(void) {
    regs.SMPR1 = 0x11111111u;
    regs.SMPR2 = 0x22222222u;
    regs.SQR1 = 0x33333333u;
    regs.SQR2 = 0x44444444u;
    regs.SQR3 = 0x55555555u;

    TEST_ASSERT_EQUAL(ADC_OK, init_adc(ADC_RES_12BIT).status);

    TEST_ASSERT_EQUAL_HEX32(0x11111111u, regs.SMPR1);
    TEST_ASSERT_EQUAL_HEX32(0x22222222u, regs.SMPR2);
    TEST_ASSERT_EQUAL_HEX32(0x33333333u, regs.SQR1);
    TEST_ASSERT_EQUAL_HEX32(0x44444444u, regs.SQR2);
    TEST_ASSERT_EQUAL_HEX32(0x55555555u, regs.SQR3);
}

void test_init_fills_the_handle(void) {
    Adc_t out = {0};
    const Adc_Config config = {.resolution = ADC_RES_10BIT};

    TEST_ASSERT_EQUAL(ADC_OK, adc_init(&out, &regs, &common, &config, APB2_HZ).status);

    TEST_ASSERT_EQUAL_PTR(&regs, out.regs);
    TEST_ASSERT_EQUAL_PTR(&common, out.common);
    TEST_ASSERT_EQUAL_UINT32(APB2_HZ, out.pclk2_hz);
    TEST_ASSERT_EQUAL(ADC_RES_10BIT, out.config.resolution);
}

void test_init_with_a_resolution_the_chip_does_not_have_fails_and_writes_nothing(void) {
    regs.CR1 = 0x12345678u;
    adc = (Adc_t){.regs = nullptr};

    const Adc_Result_t result = init_adc((ADC_RESOLUTION)4);

    TEST_ASSERT_EQUAL(ADC_ERR_CONFIG, result.status);
    TEST_ASSERT_EQUAL_UINT32(4u, result.code);
    TEST_ASSERT_EQUAL_HEX32(0x12345678u, regs.CR1);
    TEST_ASSERT_EQUAL_HEX32(0u, regs.CR2);
    TEST_ASSERT_NULL(adc.regs);                                     // the handle is only written on success
}

void test_init_with_null_arguments_fails_with_null(void) {
    const Adc_Config config = {.resolution = ADC_RES_12BIT};

    TEST_ASSERT_EQUAL(ADC_ERR_NULL, adc_init(nullptr, &regs, &common, &config, APB2_HZ).status);
    TEST_ASSERT_EQUAL(ADC_ERR_NULL, adc_init(&adc, nullptr, &common, &config, APB2_HZ).status);
    TEST_ASSERT_EQUAL(ADC_ERR_NULL, adc_init(&adc, &regs, nullptr, &config, APB2_HZ).status);
    TEST_ASSERT_EQUAL(ADC_ERR_NULL, adc_init(&adc, &regs, &common, nullptr, APB2_HZ).status);
    TEST_ASSERT_EQUAL_HEX32(0u, regs.CR2);
}

/* ---- adc_sample_time ---------------------------------------------------- */

void test_sample_time_of_channel_0_is_the_bottom_field_of_smpr2(void) {
    TEST_ASSERT_EQUAL(ADC_OK, adc_sample_time(&adc, 0u, ADC_SAMPLE_480_CYCLES).status);

    TEST_ASSERT_EQUAL_HEX32(0x00000007u, regs.SMPR2);
    TEST_ASSERT_EQUAL_HEX32(0u, regs.SMPR1);
}

void test_sample_time_of_channel_9_is_the_top_field_of_smpr2(void) {
    TEST_ASSERT_EQUAL(ADC_OK, adc_sample_time(&adc, 9u, ADC_SAMPLE_480_CYCLES).status);

    TEST_ASSERT_EQUAL_HEX32(0x38000000u, regs.SMPR2);               // bits 29:27
    TEST_ASSERT_EQUAL_HEX32(0u, regs.SMPR1);
}

void test_sample_time_of_channel_10_is_the_bottom_field_of_smpr1(void) {
    TEST_ASSERT_EQUAL(ADC_OK, adc_sample_time(&adc, 10u, ADC_SAMPLE_480_CYCLES).status);

    TEST_ASSERT_EQUAL_HEX32(0x00000007u, regs.SMPR1);
    TEST_ASSERT_EQUAL_HEX32(0u, regs.SMPR2);
}

void test_sample_time_of_channel_18_is_the_top_field_of_smpr1(void) {
    TEST_ASSERT_EQUAL(ADC_OK, adc_sample_time(&adc, 18u, ADC_SAMPLE_480_CYCLES).status);

    TEST_ASSERT_EQUAL_HEX32(0x07000000u, regs.SMPR1);               // bits 26:24
    TEST_ASSERT_EQUAL_HEX32(0u, regs.SMPR2);
}

void test_sample_time_writes_the_value_not_just_the_bits_of_a_480(void) {
    TEST_ASSERT_EQUAL(ADC_OK, adc_sample_time(&adc, 1u, ADC_SAMPLE_84_CYCLES).status);     // 4

    TEST_ASSERT_EQUAL_HEX32(0x00000020u, regs.SMPR2);               // 4 << 3
}

void test_sample_time_keeps_the_other_channels_and_replaces_the_old_value(void) {
    regs.SMPR2 = 0xFFFFFFFFu;

    TEST_ASSERT_EQUAL(ADC_OK, adc_sample_time(&adc, 2u, ADC_SAMPLE_3_CYCLES).status);

    TEST_ASSERT_EQUAL_HEX32(0xFFFFFE3Fu, regs.SMPR2);               // bits 8:6 cleared, the rest ones
}

void test_sample_time_with_a_channel_or_time_that_does_not_exist_fails_and_writes_nothing(void) {
    const Adc_Result_t bad_channel = adc_sample_time(&adc, 19u, ADC_SAMPLE_3_CYCLES);
    const Adc_Result_t bad_time = adc_sample_time(&adc, 0u, (ADC_SAMPLE_TIME)8);

    TEST_ASSERT_EQUAL(ADC_ERR_CONFIG, bad_channel.status);
    TEST_ASSERT_EQUAL_UINT32(19u, bad_channel.code);
    TEST_ASSERT_EQUAL(ADC_ERR_CONFIG, bad_time.status);
    TEST_ASSERT_EQUAL_UINT32(8u, bad_time.code);
    TEST_ASSERT_EQUAL_HEX32(0u, regs.SMPR1);
    TEST_ASSERT_EQUAL_HEX32(0u, regs.SMPR2);
}

void test_sample_time_with_null_or_a_handle_without_the_shared_block_fails(void) {
    Adc_t without_common = {.regs = &regs};

    TEST_ASSERT_EQUAL(ADC_ERR_NULL, adc_sample_time(nullptr, 0u, ADC_SAMPLE_3_CYCLES).status);
    TEST_ASSERT_EQUAL(ADC_ERR_NULL, adc_sample_time(&without_common, 0u, ADC_SAMPLE_3_CYCLES).status);
}

/* ---- adc_sample_time: the minimums of the internal channels -------------- */

// the divider as the board sets it: 90 MHz / 4 = 22.5 MHz, so 10 us is 225 cycles
static void divide_by_4(void) {
    common.CCR = (uint32_t)ADC_PRESCALER_DIV4 << 16;
}

void test_sample_time_of_vrefint_under_10_us_fails_and_writes_nothing(void) {
    divide_by_4();

    const Adc_Result_t result = adc_sample_time(&adc, 17u, ADC_SAMPLE_144_CYCLES);     // 6.4 us

    TEST_ASSERT_EQUAL(ADC_ERR_CONFIG, result.status);
    TEST_ASSERT_EQUAL_UINT32(225u, result.code);
    TEST_ASSERT_EQUAL_HEX32(0u, regs.SMPR1);
}

void test_sample_time_of_the_temperature_sensor_under_10_us_fails_and_writes_nothing(void) {
    divide_by_4();

    const Adc_Result_t result = adc_sample_time(&adc, 18u, ADC_SAMPLE_144_CYCLES);

    TEST_ASSERT_EQUAL(ADC_ERR_CONFIG, result.status);
    TEST_ASSERT_EQUAL_UINT32(225u, result.code);
    TEST_ASSERT_EQUAL_HEX32(0u, regs.SMPR1);
}

void test_sample_time_of_the_internal_channels_at_10_us_or_more_is_accepted(void) {
    divide_by_4();

    TEST_ASSERT_EQUAL(ADC_OK, adc_sample_time(&adc, 17u, ADC_SAMPLE_480_CYCLES).status);     // 21.3 us
    TEST_ASSERT_EQUAL(ADC_OK, adc_sample_time(&adc, 18u, ADC_SAMPLE_480_CYCLES).status);

    TEST_ASSERT_EQUAL_HEX32(0x07E00000u, regs.SMPR1);               // 7 << 21 for channel 17, 7 << 24 for 18
}

void test_sample_time_minimum_is_exactly_the_datasheet_one_not_a_cycle_less(void) {
    adc.pclk2_hz = 11200000u;                       // divider 2 (reset value): 5.6 MHz, 56 cycles are exactly 10 us

    TEST_ASSERT_EQUAL(ADC_ERR_CONFIG, adc_sample_time(&adc, 17u, ADC_SAMPLE_28_CYCLES).status);
    TEST_ASSERT_EQUAL(ADC_OK, adc_sample_time(&adc, 17u, ADC_SAMPLE_56_CYCLES).status);

    adc.pclk2_hz = 11202000u;                       // 5.601 MHz: 56 cycles are a hair under 10 us, 57 are needed

    const Adc_Result_t result = adc_sample_time(&adc, 17u, ADC_SAMPLE_56_CYCLES);

    TEST_ASSERT_EQUAL(ADC_ERR_CONFIG, result.status);
    TEST_ASSERT_EQUAL_UINT32(57u, result.code);
}

void test_sample_time_minimum_follows_the_divider_in_the_block_right_now(void) {
    common.CCR = (uint32_t)ADC_PRESCALER_DIV8 << 16;        // 90 MHz / 8 = 11.25 MHz: 144 cycles are 12.8 us

    TEST_ASSERT_EQUAL(ADC_OK, adc_sample_time(&adc, 17u, ADC_SAMPLE_144_CYCLES).status);

    divide_by_4();                                          // the same 144 cycles are 6.4 us at 22.5 MHz now

    TEST_ASSERT_EQUAL(ADC_ERR_CONFIG, adc_sample_time(&adc, 17u, ADC_SAMPLE_144_CYCLES).status);
}

void test_sample_time_of_a_clock_so_fast_that_even_480_cycles_is_short_fails(void) {
    adc.pclk2_hz = 100000000u;                      // divider 2 (reset value): 50 MHz, 480 cycles is 9.6 us

    const Adc_Result_t result = adc_sample_time(&adc, 18u, ADC_SAMPLE_480_CYCLES);

    TEST_ASSERT_EQUAL(ADC_ERR_CONFIG, result.status);
    TEST_ASSERT_EQUAL_UINT32(500u, result.code);
}

void test_sample_time_of_the_other_channels_has_no_minimum(void) {
    divide_by_4();

    TEST_ASSERT_EQUAL(ADC_OK, adc_sample_time(&adc, 0u, ADC_SAMPLE_3_CYCLES).status);
    TEST_ASSERT_EQUAL(ADC_OK, adc_sample_time(&adc, 16u, ADC_SAMPLE_3_CYCLES).status);
    TEST_ASSERT_EQUAL(ADC_OK, adc_sample_time(&adc, 15u, ADC_SAMPLE_3_CYCLES).status);
}

void test_adc_init_with_a_zero_apb2_clock_fails_and_writes_nothing(void) {
    const Adc_Config config = {.resolution = ADC_RES_8BIT};
    Adc_t out;
    memset(&out, 0xA5, sizeof out);
    Adc_t before = out;

    const Adc_Result_t result = adc_init(&out, &regs, &common, &config, 0u);

    TEST_ASSERT_EQUAL(ADC_ERR_CONFIG, result.status);
    TEST_ASSERT_EQUAL_MEMORY(&before, &out, sizeof out);
    TEST_ASSERT_EQUAL_HEX32(0u, regs.CR1);
    TEST_ASSERT_EQUAL_HEX32(0u, regs.CR2);
}

/* ---- adc_sequence ------------------------------------------------------- */

void test_sequence_of_three_channels_fills_the_low_fields_of_sqr3_and_sets_the_length(void) {
    const uint8_t channels[] = {0u, 1u, 2u};

    const Adc_Result_t result = adc_sequence(&adc, channels, 3u);

    TEST_ASSERT_EQUAL(ADC_OK, result.status);
    TEST_ASSERT_EQUAL(ADC_OP_SEQUENCE, result.operation);
    TEST_ASSERT_EQUAL_HEX32(0x00000820u, regs.SQR3);                // 0 | 1 << 5 | 2 << 10
    TEST_ASSERT_EQUAL_HEX32(0u, regs.SQR2);
    TEST_ASSERT_EQUAL_HEX32(0x00200000u, regs.SQR1);                // length 3 is written as 2
}

void test_sequence_of_one_channel_has_length_zero(void) {
    const uint8_t channels[] = {5u};

    TEST_ASSERT_EQUAL(ADC_OK, adc_sequence(&adc, channels, 1u).status);

    TEST_ASSERT_EQUAL_HEX32(0x00000005u, regs.SQR3);
    TEST_ASSERT_EQUAL_HEX32(0u, regs.SQR2);
    TEST_ASSERT_EQUAL_HEX32(0u, regs.SQR1);
}

void test_sequence_continues_in_sqr2_after_six_conversions(void) {
    const uint8_t channels[] = {1u, 2u, 3u, 4u, 5u, 6u, 7u};

    TEST_ASSERT_EQUAL(ADC_OK, adc_sequence(&adc, channels, 7u).status);

    TEST_ASSERT_EQUAL_HEX32(0x0C520C41u, regs.SQR3);                // 1, 2, 3, 4, 5, 6 at 5-bit steps
    TEST_ASSERT_EQUAL_HEX32(0x00000007u, regs.SQR2);                // the 7th is the bottom field
    TEST_ASSERT_EQUAL_HEX32(0x00600000u, regs.SQR1);                // length 7 is written as 6
}

void test_sequence_of_thirteen_puts_the_last_one_in_the_bottom_field_of_sqr1(void) {
    const uint8_t channels[] = {0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 18u};

    TEST_ASSERT_EQUAL(ADC_OK, adc_sequence(&adc, channels, 13u).status);

    TEST_ASSERT_EQUAL_HEX32(0u, regs.SQR3);
    TEST_ASSERT_EQUAL_HEX32(0u, regs.SQR2);
    TEST_ASSERT_EQUAL_HEX32(0x00C00012u, regs.SQR1);                // length 12, channel 18 = 0b10010
}

void test_sequence_of_sixteen_fills_all_three_registers(void) {
    uint8_t channels[16];
    for (uint8_t i = 0u; i < 16u; i++) {
        channels[i] = i;
    }

    TEST_ASSERT_EQUAL(ADC_OK, adc_sequence(&adc, channels, 16u).status);

    TEST_ASSERT_EQUAL_HEX32(0x0A418820u, regs.SQR3);                  // channels 0..5
    TEST_ASSERT_EQUAL_HEX32(0x16A4A0E6u, regs.SQR2);                  // channels 6..11
    TEST_ASSERT_EQUAL_HEX32(0x00F7B9ACu, regs.SQR1);                  // channels 12..15, length 15
}

void test_sequence_writes_the_registers_whole_so_nothing_of_the_old_one_stays(void) {
    regs.SQR1 = 0xFFFFFFFFu;
    regs.SQR2 = 0xFFFFFFFFu;
    regs.SQR3 = 0xFFFFFFFFu;
    const uint8_t channels[] = {3u};

    TEST_ASSERT_EQUAL(ADC_OK, adc_sequence(&adc, channels, 1u).status);

    TEST_ASSERT_EQUAL_HEX32(0x00000003u, regs.SQR3);
    TEST_ASSERT_EQUAL_HEX32(0u, regs.SQR2);
    TEST_ASSERT_EQUAL_HEX32(0u, regs.SQR1);
}

void test_sequence_with_a_wrong_count_or_channel_fails_and_writes_nothing(void) {
    const uint8_t good[] = {1u, 2u};
    const uint8_t bad_last[] = {1u, 2u, 19u};
    const uint8_t seventeen[17] = {0};
    regs.SQR3 = 0x12345678u;

    TEST_ASSERT_EQUAL(ADC_ERR_CONFIG, adc_sequence(&adc, good, 0u).status);
    TEST_ASSERT_EQUAL(ADC_ERR_CONFIG, adc_sequence(&adc, seventeen, 17u).status);
    const Adc_Result_t result = adc_sequence(&adc, bad_last, 3u);

    TEST_ASSERT_EQUAL(ADC_ERR_CONFIG, result.status);
    TEST_ASSERT_EQUAL_UINT32(19u, result.code);
    TEST_ASSERT_EQUAL_HEX32(0x12345678u, regs.SQR3);
    TEST_ASSERT_EQUAL_HEX32(0u, regs.SQR1);
    TEST_ASSERT_EQUAL_HEX32(0u, regs.SQR2);
}

void test_sequence_with_null_fails(void) {
    const uint8_t channels[] = {1u};

    TEST_ASSERT_EQUAL(ADC_ERR_NULL, adc_sequence(nullptr, channels, 1u).status);
    TEST_ASSERT_EQUAL(ADC_ERR_NULL, adc_sequence(&adc, nullptr, 1u).status);
}

/* ---- adc_start, adc_flags, adc_read ------------------------------------- */

void test_start_sets_swstart_and_keeps_adon(void) {
    regs.CR2 = CR2_ADON;

    adc_start(&adc);

    TEST_ASSERT_EQUAL_HEX32(CR2_ADON | CR2_SWSTART, regs.CR2);
}

void test_start_clears_the_status_flags_first(void) {
    regs.SR = SR_EOC | SR_OVR;

    adc_start(&adc);

    TEST_ASSERT_EQUAL_HEX32(0u, regs.SR);
}

void test_flags_are_the_status_register(void) {
    regs.SR = SR_EOC | SR_OVR;

    TEST_ASSERT_EQUAL_HEX32(SR_EOC | SR_OVR, adc_flags(&adc));
}

void test_read_returns_the_data_register_as_16_bits(void) {
    regs.DR = 0xABCD1234u;

    TEST_ASSERT_EQUAL_HEX16(0x1234u, adc_read(&adc));
}

/* ---- adc_convert -------------------------------------------------------- */

void test_convert_sets_the_sequence_then_starts_then_waits_then_reads(void) {
    uint16_t value = 0u;
    dr_after_wait = 0x0ABCu;

    const Adc_Result_t result = adc_convert(&adc, 7u, &value, 1234u);

    TEST_ASSERT_EQUAL(ADC_OK, result.status);
    TEST_ASSERT_EQUAL(ADC_OP_CONVERT, result.operation);
    TEST_ASSERT_EQUAL_UINT16(0x0ABCu, value);
    TEST_ASSERT_EQUAL_UINT32(1u, wait_calls);
    TEST_ASSERT_EQUAL_HEX32(0x00000007u, sqr3_when_waited);         // the channel was set before the wait
    TEST_ASSERT_EQUAL_HEX32(0u, sqr1_when_waited);                  // a sequence of one
    TEST_ASSERT_EQUAL_HEX32(CR2_SWSTART, cr2_when_waited & CR2_SWSTART);
}

void test_convert_waits_for_the_end_of_conversion_flag_with_the_given_countdown(void) {
    uint16_t value = 0u;

    TEST_ASSERT_EQUAL(ADC_OK, adc_convert(&adc, 1u, &value, 1234u).status);

    TEST_ASSERT_EQUAL_PTR(&regs.SR, wait_reg);
    TEST_ASSERT_EQUAL_HEX32(SR_EOC, wait_mask);
    TEST_ASSERT_EQUAL_HEX32(SR_EOC, wait_value);
    TEST_ASSERT_EQUAL_UINT32(1234u, wait_countdown);
}

void test_convert_when_the_conversion_does_not_end_times_out_and_leaves_the_value_alone(void) {
    uint16_t value = 0x5555u;
    wait_result = false;
    sr_after_wait = 0x1u;

    const Adc_Result_t result = adc_convert(&adc, 1u, &value, 10u);

    TEST_ASSERT_EQUAL(ADC_ERR_TIMEOUT, result.status);
    TEST_ASSERT_EQUAL(ADC_OP_CONVERT, result.operation);
    TEST_ASSERT_EQUAL_UINT32(0x1u, result.code);                    // the SR at that moment
    TEST_ASSERT_NOT_EQUAL_UINT32(0u, result.line);
    TEST_ASSERT_EQUAL_UINT16(0x5555u, value);
}

void test_convert_when_a_result_was_lost_fails_with_overrun(void) {
    uint16_t value = 0x5555u;
    sr_after_wait = SR_EOC | SR_OVR;

    const Adc_Result_t result = adc_convert(&adc, 1u, &value, 10u);

    TEST_ASSERT_EQUAL(ADC_ERR_OVERRUN, result.status);
    TEST_ASSERT_EQUAL_HEX32(SR_EOC | SR_OVR, result.code);
    TEST_ASSERT_EQUAL_UINT16(0x5555u, value);
}

void test_convert_of_a_channel_that_does_not_exist_fails_before_it_starts_anything(void) {
    uint16_t value = 0u;

    const Adc_Result_t result = adc_convert(&adc, 19u, &value, 10u);

    TEST_ASSERT_EQUAL(ADC_ERR_CONFIG, result.status);
    TEST_ASSERT_EQUAL(ADC_OP_CONVERT, result.operation);
    TEST_ASSERT_EQUAL_UINT32(19u, result.code);
    TEST_ASSERT_EQUAL_UINT32(0u, wait_calls);
    TEST_ASSERT_EQUAL_HEX32(0u, regs.CR2);
}

void test_convert_with_null_arguments_fails_with_null(void) {
    uint16_t value = 0u;

    TEST_ASSERT_EQUAL(ADC_ERR_NULL, adc_convert(nullptr, 1u, &value, 10u).status);
    TEST_ASSERT_EQUAL(ADC_ERR_NULL, adc_convert(&adc, 1u, nullptr, 10u).status);
    TEST_ASSERT_EQUAL_UINT32(0u, wait_calls);
}

/* ---- the numbers the datasheet gave -------------------------------------- */

void test_the_constants_are_the_datasheets(void) {
    TEST_ASSERT_EQUAL_UINT32(36000000u, ADC_CLOCK_MAX_HZ);
    TEST_ASSERT_EQUAL_UINT32(10000u, ADC_MIN_SAMPLE_NS_TEMPERATURE);
    TEST_ASSERT_EQUAL_UINT32(10000u, ADC_MIN_SAMPLE_NS_VREFINT);
    TEST_ASSERT_EQUAL_UINT32(5000u, ADC_MIN_SAMPLE_NS_VBAT);
    TEST_ASSERT_EQUAL_HEX32(0x1FFF7A2Au, (uint32_t)ADC_VREFINT_CAL_ADDRESS);
    TEST_ASSERT_EQUAL_UINT8(17u, ADC_CHANNEL_VREFINT);
    TEST_ASSERT_EQUAL_UINT8(18u, ADC_CHANNEL_TEMPERATURE);
    TEST_ASSERT_EQUAL_UINT8(18u, ADC_CHANNEL_VBAT);
}

/* ---- scan, trigger and DMA request ----------------------------------------
 * From RM0390: CR1 SCAN bit 8 (0x100); CR2 CONT bit 1, DMA bit 8 (0x100), DDS bit 9 (0x200),
 * EOCS bit 10 (0x400), EXTSEL bits 27:24 (TIM8 TRGO is 0b1110, so 0x0E000000), EXTEN bits 29:28
 * (rising edge is 0b01, so 0x10000000). */

#define CR1_SCAN        0x00000100u
#define CR2_CONT        0x00000002u
#define CR2_DMA         0x00000100u
#define CR2_DDS         0x00000200u
#define CR2_EOCS        0x00000400u
#define CR2_EXTSEL_MASK 0x0F000000u
#define CR2_EXTSEL_TIM8 0x0E000000u
#define CR2_EXTEN_MASK  0x30000000u
#define CR2_EXTEN_RISE  0x10000000u

void test_scan_config_turns_on_scan_mode_and_keeps_the_resolution(void) {
    TEST_ASSERT_EQUAL(ADC_OK, init_adc(ADC_RES_8BIT).status);

    TEST_ASSERT_EQUAL(ADC_OK, adc_scan_config(&adc, ADC_TRIGGER_TIM8_TRGO).status);

    TEST_ASSERT_EQUAL_HEX32(CR1_SCAN | 0x02000000u, regs.CR1);
}

void test_scan_config_is_one_pass_per_trigger_and_flags_every_conversion(void) {
    regs.CR2 = CR2_ADON | CR2_CONT;

    TEST_ASSERT_EQUAL(ADC_OK, adc_scan_config(&adc, ADC_TRIGGER_SOFTWARE).status);

    TEST_ASSERT_EQUAL_HEX32(CR2_ADON | CR2_EOCS, regs.CR2);     // CONT cleared, EOCS set, ADON kept
}

void test_scan_config_with_tim8_selects_its_trgo_but_does_not_arm_it(void) {
    TEST_ASSERT_EQUAL(ADC_OK, adc_scan_config(&adc, ADC_TRIGGER_TIM8_TRGO).status);

    TEST_ASSERT_EQUAL_HEX32(CR2_EXTSEL_TIM8, regs.CR2 & CR2_EXTSEL_MASK);
    TEST_ASSERT_EQUAL_HEX32(0u, regs.CR2 & CR2_EXTEN_MASK);
}

void test_scan_config_with_the_software_trigger_clears_a_trigger_chosen_before(void) {
    regs.CR2 = CR2_ADON | CR2_EXTSEL_TIM8 | CR2_EXTEN_RISE;

    TEST_ASSERT_EQUAL(ADC_OK, adc_scan_config(&adc, ADC_TRIGGER_SOFTWARE).status);

    TEST_ASSERT_EQUAL_HEX32(0u, regs.CR2 & (CR2_EXTSEL_MASK | CR2_EXTEN_MASK));
    TEST_ASSERT_EQUAL_HEX32(CR2_ADON, regs.CR2 & CR2_ADON);
}

void test_scan_config_disarms_a_trigger_that_was_armed(void) {
    regs.CR2 = CR2_EXTEN_RISE;

    TEST_ASSERT_EQUAL(ADC_OK, adc_scan_config(&adc, ADC_TRIGGER_TIM8_TRGO).status);

    TEST_ASSERT_EQUAL_HEX32(0u, regs.CR2 & CR2_EXTEN_MASK);
}

void test_scan_config_keeps_the_dma_bits(void) {
    regs.CR2 = CR2_DMA | CR2_DDS;

    TEST_ASSERT_EQUAL(ADC_OK, adc_scan_config(&adc, ADC_TRIGGER_TIM8_TRGO).status);

    TEST_ASSERT_EQUAL_HEX32(CR2_DMA | CR2_DDS, regs.CR2 & (CR2_DMA | CR2_DDS));
}

void test_scan_config_remembers_the_trigger(void) {
    TEST_ASSERT_EQUAL(ADC_TRIGGER_SOFTWARE, adc.trigger);

    TEST_ASSERT_EQUAL(ADC_OK, adc_scan_config(&adc, ADC_TRIGGER_TIM8_TRGO).status);

    TEST_ASSERT_EQUAL(ADC_TRIGGER_TIM8_TRGO, adc.trigger);
}

void test_scan_config_with_a_trigger_that_does_not_exist_fails_and_writes_nothing(void) {
    regs.CR1 = 0x11u;
    regs.CR2 = 0x22u;

    const Adc_Result_t result = adc_scan_config(&adc, (ADC_TRIGGER)9);

    TEST_ASSERT_EQUAL(ADC_ERR_CONFIG, result.status);
    TEST_ASSERT_EQUAL(ADC_OP_SCAN, result.operation);
    TEST_ASSERT_EQUAL_UINT32(9u, result.code);
    TEST_ASSERT_EQUAL_HEX32(0x11u, regs.CR1);
    TEST_ASSERT_EQUAL_HEX32(0x22u, regs.CR2);
    TEST_ASSERT_EQUAL(ADC_TRIGGER_SOFTWARE, adc.trigger);
}

void test_scan_config_with_null_fails(void) {
    TEST_ASSERT_EQUAL(ADC_ERR_NULL, adc_scan_config(nullptr, ADC_TRIGGER_TIM8_TRGO).status);
}

void test_arm_sets_the_rising_edge_for_a_timer_trigger_and_keeps_the_rest(void) {
    TEST_ASSERT_EQUAL(ADC_OK, adc_scan_config(&adc, ADC_TRIGGER_TIM8_TRGO).status);
    const uint32_t before = regs.CR2;

    adc_trigger_arm(&adc);

    TEST_ASSERT_EQUAL_HEX32(before | CR2_EXTEN_RISE, regs.CR2);
}

void test_arm_with_the_software_trigger_does_nothing(void) {
    TEST_ASSERT_EQUAL(ADC_OK, adc_scan_config(&adc, ADC_TRIGGER_SOFTWARE).status);
    const uint32_t before = regs.CR2;

    adc_trigger_arm(&adc);

    TEST_ASSERT_EQUAL_HEX32(before, regs.CR2);
}

void test_disarm_clears_only_the_edge(void) {
    regs.CR2 = CR2_ADON | CR2_EXTSEL_TIM8 | CR2_EXTEN_MASK | CR2_DMA;

    adc_trigger_disarm(&adc);

    TEST_ASSERT_EQUAL_HEX32(CR2_ADON | CR2_EXTSEL_TIM8 | CR2_DMA, regs.CR2);
}

void test_dma_request_on_sets_dma_and_dds_and_keeps_the_rest(void) {
    regs.CR2 = CR2_ADON | CR2_EXTSEL_TIM8;

    adc_dma_request(&adc, true);

    TEST_ASSERT_EQUAL_HEX32(CR2_ADON | CR2_EXTSEL_TIM8 | CR2_DMA | CR2_DDS, regs.CR2);
}

void test_dma_request_off_clears_both_and_keeps_the_rest(void) {
    regs.CR2 = CR2_ADON | CR2_EOCS | CR2_DMA | CR2_DDS;

    adc_dma_request(&adc, false);

    TEST_ASSERT_EQUAL_HEX32(CR2_ADON | CR2_EOCS, regs.CR2);
}

void test_data_address_is_the_data_register(void) {
    TEST_ASSERT_EQUAL_UINT((uintptr_t)&regs.DR, adc_data_address(&adc));
}

void test_flags_clear_writes_zero_to_the_flags_asked_for_and_one_to_the_others(void) {
    adc_flags_clear(&adc, ADC_FLAG_OVERRUN);
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFDFu, regs.SR);

    adc_flags_clear(&adc, ADC_FLAG_EOC);
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFDu, regs.SR);

    adc_flags_clear(&adc, ADC_FLAG_EOC | ADC_FLAG_OVERRUN);
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFDDu, regs.SR);
}

void test_the_flag_constants_are_the_status_register_bits(void) {
    TEST_ASSERT_EQUAL_HEX32(0x02u, ADC_FLAG_EOC);
    TEST_ASSERT_EQUAL_HEX32(0x20u, ADC_FLAG_OVERRUN);
}

void test_sequence_remembers_its_length_and_init_forgets_it(void) {
    const uint8_t channels[] = {4u, 1u, 4u, 1u};

    TEST_ASSERT_EQUAL(ADC_OK, init_adc(ADC_RES_12BIT).status);
    TEST_ASSERT_EQUAL_UINT8(0u, adc.sequence_length);

    TEST_ASSERT_EQUAL(ADC_OK, adc_sequence(&adc, channels, 4u).status);
    TEST_ASSERT_EQUAL_UINT8(4u, adc.sequence_length);

    TEST_ASSERT_EQUAL(ADC_OK, init_adc(ADC_RES_12BIT).status);
    TEST_ASSERT_EQUAL_UINT8(0u, adc.sequence_length);
    TEST_ASSERT_EQUAL(ADC_TRIGGER_SOFTWARE, adc.trigger);
}

void test_a_refused_sequence_keeps_the_length_of_the_one_before(void) {
    const uint8_t good[] = {4u, 1u};
    const uint8_t bad[] = {4u, 19u, 1u};

    TEST_ASSERT_EQUAL(ADC_OK, adc_sequence(&adc, good, 2u).status);
    TEST_ASSERT_EQUAL(ADC_ERR_CONFIG, adc_sequence(&adc, bad, 3u).status);

    TEST_ASSERT_EQUAL_UINT8(2u, adc.sequence_length);
}

/* ---- adc_common_verify ---------------------------------------------------
 * ADCPRE is bits 17:16 of CCR (/2 0, /4 0x00010000, /6 0x00020000, /8 0x00030000). At 90 MHz:
 * /2 is 45 MHz (over the 36 MHz limit), /4 22.5 MHz, /6 15 MHz, /8 11.25 MHz. */

void test_verify_passes_when_the_field_is_what_is_expected(void) {
    common.CCR = 0x00010000u;

    const Adc_Result_t result = adc_common_verify(&common, ADC_PRESCALER_DIV4, APB2_HZ);

    TEST_ASSERT_EQUAL(ADC_OK, result.status);
    TEST_ASSERT_EQUAL(ADC_OP_COMMON_VERIFY, result.operation);
}

void test_verify_passes_for_each_divider_that_gives_a_legal_clock(void) {
    common.CCR = 0x00020000u;
    TEST_ASSERT_EQUAL(ADC_OK, adc_common_verify(&common, ADC_PRESCALER_DIV6, APB2_HZ).status);

    common.CCR = 0x00030000u;
    TEST_ASSERT_EQUAL(ADC_OK, adc_common_verify(&common, ADC_PRESCALER_DIV8, APB2_HZ).status);
}

void test_verify_refuses_a_different_divider_and_says_which_one_is_there(void) {
    common.CCR = 0x00030000u;                        // /8

    const Adc_Result_t result = adc_common_verify(&common, ADC_PRESCALER_DIV4, APB2_HZ);

    TEST_ASSERT_EQUAL(ADC_ERR_CONFIG, result.status);
    TEST_ASSERT_EQUAL_UINT32(ADC_PRESCALER_DIV8, result.code);
}

void test_verify_sees_the_reset_value_as_a_divider_that_was_never_set(void) {
    common.CCR = 0u;                                 // reset: /2

    const Adc_Result_t result = adc_common_verify(&common, ADC_PRESCALER_DIV4, APB2_HZ);

    TEST_ASSERT_EQUAL(ADC_ERR_CONFIG, result.status);
    TEST_ASSERT_EQUAL_UINT32(ADC_PRESCALER_DIV2, result.code);
}

void test_verify_refuses_an_expected_divider_that_is_too_fast_even_when_it_matches(void) {
    common.CCR = 0u;                                 // /2 is there, and is what is asked for

    const Adc_Result_t result = adc_common_verify(&common, ADC_PRESCALER_DIV2, APB2_HZ);

    TEST_ASSERT_EQUAL(ADC_ERR_CONFIG, result.status);
    TEST_ASSERT_EQUAL_UINT32(45000000u, result.code);
}

void test_verify_allows_exactly_36_mhz(void) {
    common.CCR = 0u;                                 // /2 of 72 MHz

    TEST_ASSERT_EQUAL(ADC_OK, adc_common_verify(&common, ADC_PRESCALER_DIV2, 72000000u).status);
}

void test_verify_ignores_the_other_ccr_bits(void) {
    common.CCR = CCR_TSVREFE | CCR_VBATE | 0x00010000u;

    TEST_ASSERT_EQUAL(ADC_OK, adc_common_verify(&common, ADC_PRESCALER_DIV4, APB2_HZ).status);
}

void test_verify_writes_nothing(void) {
    ADC_Common_TypeDef before;
    common.CCR = 0x00A10000u;
    memcpy(&before, &common, sizeof common);

    (void)adc_common_verify(&common, ADC_PRESCALER_DIV8, APB2_HZ);
    (void)adc_common_verify(&common, ADC_PRESCALER_DIV4, APB2_HZ);

    TEST_ASSERT_EQUAL_MEMORY(&before, &common, sizeof common);
}

void test_verify_refuses_a_divider_the_chip_does_not_have_and_null(void) {
    const Adc_Result_t result = adc_common_verify(&common, (ADC_PRESCALER)4, APB2_HZ);

    TEST_ASSERT_EQUAL(ADC_ERR_CONFIG, result.status);
    TEST_ASSERT_EQUAL_UINT32(4u, result.code);
    TEST_ASSERT_EQUAL(ADC_ERR_NULL, adc_common_verify(nullptr, ADC_PRESCALER_DIV4, APB2_HZ).status);
}

static void run_scan_tests(void) {
    RUN_TEST(test_scan_config_turns_on_scan_mode_and_keeps_the_resolution);
    RUN_TEST(test_scan_config_is_one_pass_per_trigger_and_flags_every_conversion);
    RUN_TEST(test_scan_config_with_tim8_selects_its_trgo_but_does_not_arm_it);
    RUN_TEST(test_scan_config_with_the_software_trigger_clears_a_trigger_chosen_before);
    RUN_TEST(test_scan_config_disarms_a_trigger_that_was_armed);
    RUN_TEST(test_scan_config_keeps_the_dma_bits);
    RUN_TEST(test_scan_config_remembers_the_trigger);
    RUN_TEST(test_scan_config_with_a_trigger_that_does_not_exist_fails_and_writes_nothing);
    RUN_TEST(test_scan_config_with_null_fails);
    RUN_TEST(test_arm_sets_the_rising_edge_for_a_timer_trigger_and_keeps_the_rest);
    RUN_TEST(test_arm_with_the_software_trigger_does_nothing);
    RUN_TEST(test_disarm_clears_only_the_edge);
    RUN_TEST(test_dma_request_on_sets_dma_and_dds_and_keeps_the_rest);
    RUN_TEST(test_dma_request_off_clears_both_and_keeps_the_rest);
    RUN_TEST(test_data_address_is_the_data_register);
    RUN_TEST(test_flags_clear_writes_zero_to_the_flags_asked_for_and_one_to_the_others);
    RUN_TEST(test_the_flag_constants_are_the_status_register_bits);
    RUN_TEST(test_sequence_remembers_its_length_and_init_forgets_it);
    RUN_TEST(test_a_refused_sequence_keeps_the_length_of_the_one_before);
    RUN_TEST(test_verify_passes_when_the_field_is_what_is_expected);
    RUN_TEST(test_verify_passes_for_each_divider_that_gives_a_legal_clock);
    RUN_TEST(test_verify_refuses_a_different_divider_and_says_which_one_is_there);
    RUN_TEST(test_verify_sees_the_reset_value_as_a_divider_that_was_never_set);
    RUN_TEST(test_verify_refuses_an_expected_divider_that_is_too_fast_even_when_it_matches);
    RUN_TEST(test_verify_allows_exactly_36_mhz);
    RUN_TEST(test_verify_ignores_the_other_ccr_bits);
    RUN_TEST(test_verify_writes_nothing);
    RUN_TEST(test_verify_refuses_a_divider_the_chip_does_not_have_and_null);
}


static void run_clock_internal_and_sample_time_tests(void) {
    RUN_TEST(test_clock_is_the_apb2_clock_divided_by_2_4_6_or_8);
    RUN_TEST(test_common_init_divides_by_4_at_90_mhz_and_writes_the_field);
    RUN_TEST(test_common_init_writes_each_divider_to_bits_17_16);
    RUN_TEST(test_common_init_refuses_a_divider_that_would_pass_36_mhz_and_writes_nothing);
    RUN_TEST(test_common_init_allows_exactly_36_mhz);
    RUN_TEST(test_common_init_keeps_the_other_ccr_bits_and_replaces_the_old_divider);
    RUN_TEST(test_common_init_writes_only_ccr);
    RUN_TEST(test_common_init_with_null_or_a_divider_that_does_not_exist_fails);
    RUN_TEST(test_internal_select_temperature_sets_the_shared_tsvrefe_switch);
    RUN_TEST(test_internal_select_vrefint_sets_the_same_switch);
    RUN_TEST(test_internal_select_temperature_and_vrefint_together_need_only_that_switch);
    RUN_TEST(test_internal_select_vbat_sets_vbate);
    RUN_TEST(test_internal_select_vbat_with_vrefint_sets_both_switches);
    RUN_TEST(test_internal_select_refuses_temperature_with_vbat_because_both_are_channel_18);
    RUN_TEST(test_internal_select_switches_off_what_is_not_asked_for);
    RUN_TEST(test_internal_select_none_switches_both_off);
    RUN_TEST(test_internal_select_keeps_the_divider);
    RUN_TEST(test_internal_select_with_a_bit_that_is_no_channel_fails_and_writes_nothing);
    RUN_TEST(test_internal_select_with_null_or_a_handle_without_the_shared_block_fails);
    RUN_TEST(test_sample_time_for_the_temperature_sensor_at_22_5_mhz_is_480_cycles);
    RUN_TEST(test_sample_time_for_vbat_at_22_5_mhz_is_144_cycles_because_112_falls_just_short);
    RUN_TEST(test_sample_time_for_takes_the_smallest_setting_that_is_long_enough);
    RUN_TEST(test_sample_time_for_rounds_the_needed_cycles_up);
    RUN_TEST(test_sample_time_for_480_cycles_is_the_limit_and_beyond_it_fails_with_the_cycles_needed);
    RUN_TEST(test_sample_time_for_does_not_overflow_with_long_times_and_fast_clocks);
    RUN_TEST(test_sample_time_for_with_null_or_a_zero_clock_fails);
}

static void run_init_and_channel_tests(void) {
    RUN_TEST(test_init_powers_the_adc_on_in_single_conversion_mode);
    RUN_TEST(test_init_writes_each_resolution_to_bits_25_24_of_cr1);
    RUN_TEST(test_init_writes_cr1_and_cr2_whole_so_no_mode_of_before_survives);
    RUN_TEST(test_init_leaves_the_sample_time_and_sequence_registers_alone);
    RUN_TEST(test_init_fills_the_handle);
    RUN_TEST(test_init_with_a_resolution_the_chip_does_not_have_fails_and_writes_nothing);
    RUN_TEST(test_init_with_null_arguments_fails_with_null);
    RUN_TEST(test_sample_time_of_channel_0_is_the_bottom_field_of_smpr2);
    RUN_TEST(test_sample_time_of_channel_9_is_the_top_field_of_smpr2);
    RUN_TEST(test_sample_time_of_channel_10_is_the_bottom_field_of_smpr1);
    RUN_TEST(test_sample_time_of_channel_18_is_the_top_field_of_smpr1);
    RUN_TEST(test_sample_time_writes_the_value_not_just_the_bits_of_a_480);
    RUN_TEST(test_sample_time_keeps_the_other_channels_and_replaces_the_old_value);
    RUN_TEST(test_sample_time_with_a_channel_or_time_that_does_not_exist_fails_and_writes_nothing);
    RUN_TEST(test_sample_time_with_null_or_a_handle_without_the_shared_block_fails);
    RUN_TEST(test_sample_time_of_vrefint_under_10_us_fails_and_writes_nothing);
    RUN_TEST(test_sample_time_of_the_temperature_sensor_under_10_us_fails_and_writes_nothing);
    RUN_TEST(test_sample_time_of_the_internal_channels_at_10_us_or_more_is_accepted);
    RUN_TEST(test_sample_time_minimum_is_exactly_the_datasheet_one_not_a_cycle_less);
    RUN_TEST(test_sample_time_minimum_follows_the_divider_in_the_block_right_now);
    RUN_TEST(test_sample_time_of_a_clock_so_fast_that_even_480_cycles_is_short_fails);
    RUN_TEST(test_sample_time_of_the_other_channels_has_no_minimum);
    RUN_TEST(test_adc_init_with_a_zero_apb2_clock_fails_and_writes_nothing);
    RUN_TEST(test_sequence_of_three_channels_fills_the_low_fields_of_sqr3_and_sets_the_length);
    RUN_TEST(test_sequence_of_one_channel_has_length_zero);
    RUN_TEST(test_sequence_continues_in_sqr2_after_six_conversions);
    RUN_TEST(test_sequence_of_thirteen_puts_the_last_one_in_the_bottom_field_of_sqr1);
    RUN_TEST(test_sequence_of_sixteen_fills_all_three_registers);
    RUN_TEST(test_sequence_writes_the_registers_whole_so_nothing_of_the_old_one_stays);
    RUN_TEST(test_sequence_with_a_wrong_count_or_channel_fails_and_writes_nothing);
    RUN_TEST(test_sequence_with_null_fails);
}

static void run_start_convert_tests(void) {
    RUN_TEST(test_start_sets_swstart_and_keeps_adon);
    RUN_TEST(test_start_clears_the_status_flags_first);
    RUN_TEST(test_flags_are_the_status_register);
    RUN_TEST(test_read_returns_the_data_register_as_16_bits);
    RUN_TEST(test_convert_sets_the_sequence_then_starts_then_waits_then_reads);
    RUN_TEST(test_convert_waits_for_the_end_of_conversion_flag_with_the_given_countdown);
    RUN_TEST(test_convert_when_the_conversion_does_not_end_times_out_and_leaves_the_value_alone);
    RUN_TEST(test_convert_when_a_result_was_lost_fails_with_overrun);
    RUN_TEST(test_convert_of_a_channel_that_does_not_exist_fails_before_it_starts_anything);
    RUN_TEST(test_convert_with_null_arguments_fails_with_null);
    RUN_TEST(test_the_constants_are_the_datasheets);
}

int main(void) {
    UNITY_BEGIN();

    run_clock_internal_and_sample_time_tests();
    run_init_and_channel_tests();
    run_start_convert_tests();
    run_scan_tests();

    return UNITY_END();
}

