//
// Tests for mic_report: the levels of many blocks held as one, and the line that is written.
//
// Pure bookkeeping and text, no fakes. The expected lines are written out by hand.

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "mic_report.h"

#define FILL 0xAA

static Mic_Report_t report;
static Mic_Stats_t stats;
static char line[160];

void setUp(void) {
    report = (Mic_Report_t){0};
    stats = (Mic_Stats_t){0};
    memset(line, FILL, sizeof line);
}

void tearDown(void) {}

static Mic_Level_t block(const uint16_t min, const uint16_t max, const uint16_t mean,
                         const uint16_t rms, const uint16_t peak, const uint32_t clipped) {
    return (Mic_Level_t){.min = min, .max = max, .mean = mean, .rms = rms, .peak = peak, .clipped = clipped};
}

/* ---- mic_report_add ----------------------------------------------------- */

void test_the_first_block_is_the_report(void) {
    const Mic_Level_t first = block(1500u, 1600u, 1551u, 12u, 40u, 3u);

    mic_report_add(&report, &first);

    TEST_ASSERT_EQUAL_UINT32(1u, report.blocks);
    TEST_ASSERT_EQUAL_MEMORY(&first, &report.level, sizeof first);
}

void test_later_blocks_keep_the_loudest_rms_and_peak(void) {
    const Mic_Level_t a = block(1500u, 1600u, 1551u, 12u, 40u, 0u);
    const Mic_Level_t b = block(1500u, 1600u, 1551u, 30u, 35u, 0u);
    const Mic_Level_t c = block(1500u, 1600u, 1551u, 8u, 90u, 0u);

    mic_report_add(&report, &a);
    mic_report_add(&report, &b);
    mic_report_add(&report, &c);

    TEST_ASSERT_EQUAL_UINT16(30u, report.level.rms);
    TEST_ASSERT_EQUAL_UINT16(90u, report.level.peak);
    TEST_ASSERT_EQUAL_UINT32(3u, report.blocks);
}

void test_the_loud_block_is_kept_when_the_next_one_is_quiet(void) {
    const Mic_Level_t loud = block(1000u, 3000u, 2000u, 700u, 1000u, 0u);
    const Mic_Level_t quiet = block(1990u, 2010u, 2000u, 5u, 10u, 0u);

    mic_report_add(&report, &loud);
    mic_report_add(&report, &quiet);

    TEST_ASSERT_EQUAL_UINT16(700u, report.level.rms);
    TEST_ASSERT_EQUAL_UINT16(1000u, report.level.peak);
}

void test_later_blocks_keep_the_extremes_of_min_and_max(void) {
    const Mic_Level_t a = block(1400u, 1700u, 1551u, 1u, 1u, 0u);
    const Mic_Level_t b = block(1300u, 1650u, 1551u, 1u, 1u, 0u);
    const Mic_Level_t c = block(1450u, 1800u, 1551u, 1u, 1u, 0u);

    mic_report_add(&report, &a);
    mic_report_add(&report, &b);
    mic_report_add(&report, &c);

    TEST_ASSERT_EQUAL_UINT16(1300u, report.level.min);
    TEST_ASSERT_EQUAL_UINT16(1800u, report.level.max);
}

void test_the_offset_is_the_one_of_the_last_block(void) {
    const Mic_Level_t a = block(1500u, 1600u, 1551u, 1u, 1u, 0u);
    const Mic_Level_t b = block(1500u, 1600u, 1560u, 1u, 1u, 0u);

    mic_report_add(&report, &a);
    mic_report_add(&report, &b);

    TEST_ASSERT_EQUAL_UINT16(1560u, report.level.mean);
}

void test_the_clipping_of_all_the_blocks_adds_up(void) {
    const Mic_Level_t a = block(0u, 4095u, 2000u, 1u, 1u, 3u);
    const Mic_Level_t b = block(0u, 4095u, 2000u, 1u, 1u, 0u);
    const Mic_Level_t c = block(0u, 4095u, 2000u, 1u, 1u, 4u);

    mic_report_add(&report, &a);
    mic_report_add(&report, &b);
    mic_report_add(&report, &c);

    TEST_ASSERT_EQUAL_UINT32(7u, report.level.clipped);
}

void test_a_report_started_again_from_zeros_forgets_the_blocks_before(void) {
    const Mic_Level_t loud = block(0u, 4095u, 2000u, 900u, 2000u, 9u);
    const Mic_Level_t quiet = block(1990u, 2010u, 2000u, 5u, 10u, 0u);
    mic_report_add(&report, &loud);

    report = (Mic_Report_t){0};
    mic_report_add(&report, &quiet);

    TEST_ASSERT_EQUAL_UINT32(1u, report.blocks);
    TEST_ASSERT_EQUAL_UINT16(1990u, report.level.min);
    TEST_ASSERT_EQUAL_UINT16(5u, report.level.rms);
    TEST_ASSERT_EQUAL_UINT32(0u, report.level.clipped);
}

void test_add_with_null_does_nothing(void) {
    const Mic_Level_t a = block(1u, 2u, 1u, 1u, 1u, 1u);

    mic_report_add(nullptr, &a);
    mic_report_add(&report, nullptr);

    TEST_ASSERT_EQUAL_UINT32(0u, report.blocks);
}

/* ---- mic_report_format_line --------------------------------------------- */

static void expect_line(const char *want, const size_t len) {
    TEST_ASSERT_EQUAL_UINT32((uint32_t)strlen(want), (uint32_t)len);
    TEST_ASSERT_EQUAL_MEMORY(want, line, len);
    TEST_ASSERT_EQUAL_HEX8(FILL, (uint8_t)line[len]);                // no terminator, nothing past the line
}

void test_the_line_has_the_levels_then_the_counts_in_this_order(void) {
    const Mic_Level_t a = block(1500u, 1600u, 1551u, 12u, 40u, 3u);
    mic_report_add(&report, &a);
    stats = (Mic_Stats_t){.dropped = 5u, .dma_errors = 1u, .overruns = 2u, .recoveries = 3u};

    const size_t len = mic_report_format_line(&report, &stats, line, sizeof line);

    expect_line("mic_mean=1551 mic_rms=12 mic_peak=40 mic_clip=3 blocks=1 drop=5 err=1 ovr=2 rec=3\n", len);
}

void test_a_report_with_no_block_gives_zeros_and_blocks_0(void) {
    const size_t len = mic_report_format_line(&report, &stats, line, sizeof line);

    expect_line("mic_mean=0 mic_rms=0 mic_peak=0 mic_clip=0 blocks=0 drop=0 err=0 ovr=0 rec=0\n", len);
}

void test_counts_above_what_a_signed_field_shows_are_held_at_its_largest(void) {
    stats = (Mic_Stats_t){.dropped = 0xFFFFFFFFu, .dma_errors = 2147483648u, .overruns = 2147483647u, .recoveries = 0u};

    const size_t len = mic_report_format_line(&report, &stats, line, sizeof line);

    expect_line("mic_mean=0 mic_rms=0 mic_peak=0 mic_clip=0 blocks=0 drop=2147483647 err=2147483647 ovr=2147483647 rec=0\n", len);
}

void test_the_line_that_fits_exactly_is_written(void) {
    const char *want = "mic_mean=0 mic_rms=0 mic_peak=0 mic_clip=0 blocks=0 drop=0 err=0 ovr=0 rec=0\n";
    const size_t exact = strlen(want);

    const size_t len = mic_report_format_line(&report, &stats, line, exact);

    TEST_ASSERT_EQUAL_UINT32((uint32_t)exact, (uint32_t)len);
    TEST_ASSERT_EQUAL_MEMORY(want, line, exact);
    TEST_ASSERT_EQUAL_HEX8(FILL, (uint8_t)line[exact]);
}

void test_a_line_that_does_not_fit_by_one_byte_gives_0(void) {
    const char *want = "mic_mean=0 mic_rms=0 mic_peak=0 mic_clip=0 blocks=0 drop=0 err=0 ovr=0 rec=0\n";

    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)mic_report_format_line(&report, &stats, line, strlen(want) - 1u));
}

void test_the_format_with_a_null_argument_gives_0(void) {
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)mic_report_format_line(nullptr, &stats, line, sizeof line));
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)mic_report_format_line(&report, nullptr, line, sizeof line));
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)mic_report_format_line(&report, &stats, nullptr, sizeof line));
}

int main(void) {
    UNITY_BEGIN();

    RUN_TEST(test_the_first_block_is_the_report);
    RUN_TEST(test_later_blocks_keep_the_loudest_rms_and_peak);
    RUN_TEST(test_the_loud_block_is_kept_when_the_next_one_is_quiet);
    RUN_TEST(test_later_blocks_keep_the_extremes_of_min_and_max);
    RUN_TEST(test_the_offset_is_the_one_of_the_last_block);
    RUN_TEST(test_the_clipping_of_all_the_blocks_adds_up);
    RUN_TEST(test_a_report_started_again_from_zeros_forgets_the_blocks_before);
    RUN_TEST(test_add_with_null_does_nothing);
    RUN_TEST(test_the_line_has_the_levels_then_the_counts_in_this_order);
    RUN_TEST(test_a_report_with_no_block_gives_zeros_and_blocks_0);
    RUN_TEST(test_counts_above_what_a_signed_field_shows_are_held_at_its_largest);
    RUN_TEST(test_the_line_that_fits_exactly_is_written);
    RUN_TEST(test_a_line_that_does_not_fit_by_one_byte_gives_0);
    RUN_TEST(test_the_format_with_a_null_argument_gives_0);

    return UNITY_END();
}
