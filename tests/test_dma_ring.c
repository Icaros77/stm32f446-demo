//
// Tests for dma_ring: the CPU's side of a circular buffer that a DMA stream fills.
//
// The real dma driver runs on a fake controller and a fake stream (HISR, HIFCR, NDTR). The
// "hardware" is played by one helper:
//   stream_writes(n)   the stream writes n items: NDTR moves (and reloads at the end of a lap),
//                      and each time it passes a half of the buffer the half-transfer or the
//                      transfer-complete flag is raised and the interrupt handler runs, unless the
//                      test says the interrupt is late (isr_runs)
// dma_remaining is wrapped only to run a hook right after the position was read, to let the stream
// cross a half at the one moment where the order of the two reads matters.
//
// The ring is 16 items, so a half is 8. Stream 5 is used: its flags are in HISR / HIFCR, where
// (RM0390) stream 5 starts at bit 6: TEIF bit 9 (0x200), HTIF bit 10 (0x400), TCIF bit 11 (0x800).

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "dma_ring.h"

#define RING_SIZE 16u
#define HALF      8u

#define STREAM5_TE 0x200u
#define STREAM5_HT 0x400u
#define STREAM5_TC 0x800u

static DMA_TypeDef controller;
static DMA_Stream_TypeDef fake_stream;
static Dma_t stream;
static Dma_Ring ring;

static uint32_t total;                  // items the stream has written in all
static bool isr_runs;

// ---- the wrapped call ----

static void (*after_position)(void);

uint16_t __real_dma_remaining(const Dma_t *);

uint16_t __wrap_dma_remaining(const Dma_t *dma) {
    const uint16_t remaining = __real_dma_remaining(dma);

    if (after_position != nullptr) {
        void (*hook)(void) = after_position;
        after_position = nullptr;
        hook();
    }

    return remaining;
}

// ---- the fake hardware ----

static void raise(const uint32_t flags) {
    controller.HISR |= flags;
    (void)dma_ring_irq(&ring);
    controller.HISR = 0u;
}

static void stream_writes(const uint32_t n) {

    for (uint32_t i = 0u; i < n; i++) {
        total++;
        fake_stream.NDTR = RING_SIZE - (total & (RING_SIZE - 1u));       // reloads to the size at a lap

        if (total % HALF == 0u && isr_runs) {
            raise(((total / HALF) & 1u) != 0u ? STREAM5_HT : STREAM5_TC);
        }
    }
}

static Dma_Config good_config(void) {
    return (Dma_Config){
        .channel = 0u,
        .direction = DMA_DIR_PERIPHERAL_TO_MEMORY,
        .circular = true,
        .priority = DMA_PRIORITY_HIGH,
        .irq = DMA_IRQ_HALF_TRANSFER | DMA_IRQ_TRANSFER_COMPLETE,
    };
}

static void make_stream(const Dma_Config config) {
    TEST_ASSERT_EQUAL(DMA_OK, dma_init(&stream, &controller, &fake_stream, 5u, &config).status);
}

void setUp(void) {
    memset(&controller, 0, sizeof controller);
    memset(&fake_stream, 0, sizeof fake_stream);
    memset(&ring, 0xA5, sizeof ring);
    total = 0u;
    isr_runs = true;
    after_position = nullptr;

    make_stream(good_config());
    TEST_ASSERT_EQUAL(DMA_RING_OK, dma_ring_init(&ring, &stream, RING_SIZE).status);
    fake_stream.NDTR = RING_SIZE;           // what dma_start loads
    controller.HIFCR = 0u;
}

void tearDown(void) {}

/* ---- dma_ring_init ------------------------------------------------------ */

void test_init_binds_the_stream_and_starts_every_count_at_0(void) {
    Dma_Ring fresh;
    memset(&fresh, 0xA5, sizeof fresh);

    const Dma_Ring_Result_t result = dma_ring_init(&fresh, &stream, 64u);

    TEST_ASSERT_EQUAL(DMA_RING_OK, result.status);
    TEST_ASSERT_EQUAL_PTR(&stream, fresh.stream);
    TEST_ASSERT_EQUAL_UINT32(64u, fresh.size);
    TEST_ASSERT_EQUAL_UINT32(0u, fresh.consumed);
    TEST_ASSERT_EQUAL_UINT32(0u, atomic_load(&fresh.floor));
    TEST_ASSERT_EQUAL_UINT32(0u, fresh.dropped);
}

void test_init_again_starts_over(void) {
    stream_writes(20u);
    TEST_ASSERT_EQUAL_UINT32(16u, dma_ring_available(&ring));       // an overrun: dropped is not 0 now

    TEST_ASSERT_EQUAL(DMA_RING_OK, dma_ring_init(&ring, &stream, RING_SIZE).status);

    TEST_ASSERT_EQUAL_UINT32(0u, ring.consumed);
    TEST_ASSERT_EQUAL_UINT32(0u, atomic_load(&ring.floor));
    TEST_ASSERT_EQUAL_UINT32(0u, ring.dropped);
}

void test_init_accepts_every_power_of_two_from_2_to_32768(void) {
    Dma_Ring r;

    for (uint32_t size = 2u; size <= 32768u; size *= 2u) {
        TEST_ASSERT_EQUAL(DMA_RING_OK, dma_ring_init(&r, &stream, size).status);
    }
}

void test_init_refuses_a_size_that_is_not_a_power_of_two_from_2_to_32768_and_writes_nothing(void) {
    const uint32_t bad[] = {0u, 1u, 3u, 6u, 100u, 65536u, 32769u, 0x80000000u};

    for (size_t i = 0u; i < sizeof bad / sizeof bad[0]; i++) {
        Dma_Ring r;
        memset(&r, 0xA5, sizeof r);
        Dma_Ring before = r;

        const Dma_Ring_Result_t result = dma_ring_init(&r, &stream, bad[i]);

        TEST_ASSERT_EQUAL(DMA_RING_ERR_SIZE, result.status);
        TEST_ASSERT_EQUAL_UINT32(bad[i], result.code);
        TEST_ASSERT_NOT_EQUAL_UINT32(0u, result.line);
        TEST_ASSERT_EQUAL_MEMORY(&before, &r, sizeof r);
    }
}

void test_init_names_what_is_wrong_with_the_streams_config(void) {
    Dma_Ring r;
    Dma_Config config;

    config = good_config();
    config.circular = false;
    make_stream(config);
    TEST_ASSERT_EQUAL_UINT32(DMA_RING_BAD_NOT_CIRCULAR, dma_ring_init(&r, &stream, RING_SIZE).code);

    config = good_config();
    config.direction = DMA_DIR_MEMORY_TO_PERIPHERAL;
    make_stream(config);
    TEST_ASSERT_EQUAL_UINT32(DMA_RING_BAD_DIRECTION, dma_ring_init(&r, &stream, RING_SIZE).code);

    config = good_config();
    config.irq = DMA_IRQ_TRANSFER_COMPLETE;
    make_stream(config);
    TEST_ASSERT_EQUAL_UINT32(DMA_RING_BAD_NO_HALF_IRQ, dma_ring_init(&r, &stream, RING_SIZE).code);

    config = good_config();
    config.irq = DMA_IRQ_HALF_TRANSFER;
    make_stream(config);
    TEST_ASSERT_EQUAL_UINT32(DMA_RING_BAD_NO_FULL_IRQ, dma_ring_init(&r, &stream, RING_SIZE).code);
}

void test_init_reports_every_problem_at_once_and_writes_nothing(void) {
    Dma_Config config = {.channel = 0u, .direction = DMA_DIR_MEMORY_TO_PERIPHERAL, .circular = false};
    make_stream(config);
    Dma_Ring r;
    memset(&r, 0xA5, sizeof r);
    Dma_Ring before = r;

    const Dma_Ring_Result_t result = dma_ring_init(&r, &stream, RING_SIZE);

    TEST_ASSERT_EQUAL(DMA_RING_ERR_CONFIG, result.status);
    TEST_ASSERT_EQUAL_UINT32(0xFu, result.code);
    TEST_ASSERT_NOT_EQUAL_UINT32(0u, result.line);
    TEST_ASSERT_EQUAL_MEMORY(&before, &r, sizeof r);
}

void test_init_accepts_a_stream_that_also_watches_for_errors(void) {
    Dma_Config config = good_config();
    config.irq |= DMA_IRQ_TRANSFER_ERROR | DMA_IRQ_DIRECT_MODE_ERROR;
    make_stream(config);
    Dma_Ring r;

    TEST_ASSERT_EQUAL(DMA_RING_OK, dma_ring_init(&r, &stream, RING_SIZE).status);
}

void test_init_with_null_fails(void) {
    Dma_Ring r;
    Dma_t without_registers = {0};

    TEST_ASSERT_EQUAL(DMA_RING_ERR_NULL, dma_ring_init(nullptr, &stream, RING_SIZE).status);
    TEST_ASSERT_EQUAL(DMA_RING_ERR_NULL, dma_ring_init(&r, nullptr, RING_SIZE).status);
    TEST_ASSERT_EQUAL(DMA_RING_ERR_NULL, dma_ring_init(&r, &without_registers, RING_SIZE).status);
}

/* ---- dma_ring_irq -------------------------------------------------------- */

void test_irq_a_half_transfer_adds_half_the_buffer(void) {
    controller.HISR = STREAM5_HT;

    (void)dma_ring_irq(&ring);

    TEST_ASSERT_EQUAL_UINT32(HALF, atomic_load(&ring.floor));
}

void test_irq_a_transfer_complete_adds_half_the_buffer(void) {
    controller.HISR = STREAM5_TC;

    (void)dma_ring_irq(&ring);

    TEST_ASSERT_EQUAL_UINT32(HALF, atomic_load(&ring.floor));
}

void test_irq_both_flags_at_once_add_two_halves(void) {
    controller.HISR = STREAM5_HT | STREAM5_TC;

    (void)dma_ring_irq(&ring);

    TEST_ASSERT_EQUAL_UINT32(RING_SIZE, atomic_load(&ring.floor));
}

void test_irq_returns_the_flags_it_saw_and_clears_them(void) {
    controller.HISR = STREAM5_HT;

    const uint32_t flags = dma_ring_irq(&ring);

    TEST_ASSERT_EQUAL_HEX32(DMA_FLAG_HALF_TRANSFER, flags);
    TEST_ASSERT_EQUAL_HEX32(STREAM5_HT, controller.HIFCR);
}

void test_irq_an_error_flag_is_returned_and_cleared_but_adds_nothing(void) {
    controller.HISR = STREAM5_TE;

    const uint32_t flags = dma_ring_irq(&ring);

    TEST_ASSERT_EQUAL_HEX32(DMA_FLAG_TRANSFER_ERROR, flags);
    TEST_ASSERT_EQUAL_HEX32(STREAM5_TE, controller.HIFCR);
    TEST_ASSERT_EQUAL_UINT32(0u, atomic_load(&ring.floor));
}

void test_irq_with_no_flag_does_nothing(void) {
    controller.HISR = 0u;

    TEST_ASSERT_EQUAL_HEX32(0u, dma_ring_irq(&ring));

    TEST_ASSERT_EQUAL_UINT32(0u, atomic_load(&ring.floor));
    TEST_ASSERT_EQUAL_HEX32(0u, controller.HIFCR);
}

void test_irq_adds_up_over_several_calls(void) {
    raise(STREAM5_HT);
    raise(STREAM5_TC);
    raise(STREAM5_HT);

    TEST_ASSERT_EQUAL_UINT32(3u * HALF, atomic_load(&ring.floor));
}

void test_irq_with_a_null_ring_returns_0(void) {
    TEST_ASSERT_EQUAL_HEX32(0u, dma_ring_irq(nullptr));
}

/* ---- dma_ring_available -------------------------------------------------- */

void test_available_is_0_before_the_stream_has_written_anything(void) {
    TEST_ASSERT_EQUAL_UINT32(0u, dma_ring_available(&ring));
}

void test_available_inside_the_first_half_is_the_position(void) {
    stream_writes(5u);

    TEST_ASSERT_EQUAL_UINT32(5u, dma_ring_available(&ring));
}

void test_available_after_a_half_counts_the_half_and_the_position(void) {
    stream_writes(HALF + 3u);

    TEST_ASSERT_EQUAL_UINT32(HALF + 3u, dma_ring_available(&ring));
}

void test_available_follows_the_stream_over_many_laps_when_it_is_read_in_time(void) {
    uint32_t written = 0u;

    for (uint32_t round = 0u; round < 10u; round++) {
        stream_writes(10u);
        written += 10u;

        TEST_ASSERT_EQUAL_UINT32(10u, dma_ring_available(&ring));
        TEST_ASSERT_TRUE(dma_ring_consume(&ring, 10u));
    }

    TEST_ASSERT_EQUAL_UINT32(100u, written);
    TEST_ASSERT_EQUAL_UINT32(0u, dma_ring_available(&ring));
    TEST_ASSERT_EQUAL_UINT32(0u, dma_ring_dropped(&ring));
}

void test_available_a_full_buffer_is_not_an_overrun(void) {
    stream_writes(RING_SIZE);

    TEST_ASSERT_EQUAL_UINT32(RING_SIZE, dma_ring_available(&ring));
    TEST_ASSERT_EQUAL_UINT32(0u, dma_ring_dropped(&ring));
}

void test_available_with_the_interrupt_late_by_a_few_items_is_still_right(void) {
    isr_runs = false;
    stream_writes(HALF + 3u);                   // the half-transfer flag was never handled

    TEST_ASSERT_EQUAL_UINT32(HALF + 3u, dma_ring_available(&ring));
}

void test_available_with_the_interrupt_late_by_a_whole_lap_of_both_halves_is_still_right(void) {
    isr_runs = false;
    stream_writes(RING_SIZE);                   // both flags raised, nothing handled yet

    raise(STREAM5_HT | STREAM5_TC);

    TEST_ASSERT_EQUAL_UINT32(RING_SIZE, dma_ring_available(&ring));
    TEST_ASSERT_EQUAL_UINT32(0u, dma_ring_dropped(&ring));
}

void test_available_after_an_overrun_keeps_the_newest_buffer_and_counts_the_rest_as_dropped(void) {
    stream_writes(20u);

    TEST_ASSERT_EQUAL_UINT32(RING_SIZE, dma_ring_available(&ring));

    TEST_ASSERT_EQUAL_UINT32(4u, dma_ring_dropped(&ring));
    TEST_ASSERT_EQUAL_UINT32(4u, ring.consumed);            // the oldest 4 were skipped
}

void test_available_after_a_big_overrun_counts_every_lost_item(void) {
    stream_writes(100u);

    TEST_ASSERT_EQUAL_UINT32(RING_SIZE, dma_ring_available(&ring));

    TEST_ASSERT_EQUAL_UINT32(84u, dma_ring_dropped(&ring));
}

void test_available_asked_twice_does_not_count_an_overrun_twice(void) {
    stream_writes(20u);

    TEST_ASSERT_EQUAL_UINT32(RING_SIZE, dma_ring_available(&ring));
    TEST_ASSERT_EQUAL_UINT32(RING_SIZE, dma_ring_available(&ring));

    TEST_ASSERT_EQUAL_UINT32(4u, dma_ring_dropped(&ring));
}

void test_available_dropped_adds_up_over_several_overruns(void) {
    stream_writes(20u);
    TEST_ASSERT_EQUAL_UINT32(RING_SIZE, dma_ring_available(&ring));
    TEST_ASSERT_TRUE(dma_ring_consume(&ring, RING_SIZE));

    stream_writes(25u);
    TEST_ASSERT_EQUAL_UINT32(RING_SIZE, dma_ring_available(&ring));

    TEST_ASSERT_EQUAL_UINT32(4u + 9u, dma_ring_dropped(&ring));
}

void test_available_works_across_the_wrap_of_the_32_bit_counts(void) {
    atomic_store(&ring.floor, 0xFFFFFFF8u);
    ring.consumed = 0xFFFFFFF8u;
    total = 0xFFFFFFF8u;
    fake_stream.NDTR = RING_SIZE - (total & (RING_SIZE - 1u));

    stream_writes(HALF + 5u);                   // the floor passes 2^32 - 8 + 8 = 0 on the way

    TEST_ASSERT_EQUAL_UINT32(HALF + 5u, dma_ring_available(&ring));
}

// the byte that crosses the half arrives, and its interrupt runs, right after the position was read
static void stream_crosses_the_half(void) {
    stream_writes(1u);
}

void test_available_reads_the_interrupts_count_before_the_position(void) {
    stream_writes(HALF - 1u);                   // 7 items, the half not crossed yet
    after_position = stream_crosses_the_half;

    // position 7 with a floor of 0 is 7. Reading the floor after the position would see the
    // floor already at 8 and the position still 7, and count 8 + 15
    TEST_ASSERT_EQUAL_UINT32(HALF - 1u, dma_ring_available(&ring));
    TEST_ASSERT_EQUAL_UINT32(HALF, dma_ring_available(&ring));      // the next look sees the 8th
}

void test_available_with_a_null_ring_is_0(void) {
    TEST_ASSERT_EQUAL_UINT32(0u, dma_ring_available(nullptr));
}

/* ---- dma_ring_peek and dma_ring_consume ---------------------------------- */

void test_peek_with_nothing_waiting_is_0_and_leaves_start_alone(void) {
    uint32_t start = 0xDEADu;

    TEST_ASSERT_EQUAL_UINT32(0u, dma_ring_peek(&ring, &start));

    TEST_ASSERT_EQUAL_UINT32(0xDEADu, start);
}

void test_peek_gives_the_waiting_run_from_the_start_of_the_buffer(void) {
    uint32_t start = 0xDEADu;
    stream_writes(5u);

    TEST_ASSERT_EQUAL_UINT32(5u, dma_ring_peek(&ring, &start));

    TEST_ASSERT_EQUAL_UINT32(0u, start);
}

void test_peek_stops_at_the_end_of_the_buffer_and_the_rest_comes_after_consume(void) {
    uint32_t start = 0u;
    stream_writes(12u);
    TEST_ASSERT_TRUE(dma_ring_consume(&ring, 12u));
    stream_writes(8u);                          // items 12..19: 4 up to the end, 4 from the start

    TEST_ASSERT_EQUAL_UINT32(4u, dma_ring_peek(&ring, &start));
    TEST_ASSERT_EQUAL_UINT32(12u, start);
    TEST_ASSERT_TRUE(dma_ring_consume(&ring, 4u));

    TEST_ASSERT_EQUAL_UINT32(4u, dma_ring_peek(&ring, &start));
    TEST_ASSERT_EQUAL_UINT32(0u, start);
}

void test_peek_of_less_than_the_way_to_the_end_gives_all_of_it(void) {
    uint32_t start = 0u;
    stream_writes(6u);
    TEST_ASSERT_TRUE(dma_ring_consume(&ring, 4u));

    TEST_ASSERT_EQUAL_UINT32(2u, dma_ring_peek(&ring, &start));
    TEST_ASSERT_EQUAL_UINT32(4u, start);
}

void test_peek_does_not_consume(void) {
    uint32_t start;
    stream_writes(5u);

    TEST_ASSERT_EQUAL_UINT32(5u, dma_ring_peek(&ring, &start));
    TEST_ASSERT_EQUAL_UINT32(5u, dma_ring_peek(&ring, &start));
}

void test_peek_after_an_overrun_starts_at_the_oldest_item_that_is_left(void) {
    uint32_t start = 0u;
    stream_writes(20u);

    TEST_ASSERT_EQUAL_UINT32(12u, dma_ring_peek(&ring, &start));        // items 4..15, then 0..3 after
    TEST_ASSERT_EQUAL_UINT32(4u, start);
}

void test_consume_takes_what_it_is_given(void) {
    stream_writes(10u);

    TEST_ASSERT_TRUE(dma_ring_consume(&ring, 6u));

    TEST_ASSERT_EQUAL_UINT32(4u, dma_ring_available(&ring));
}

void test_consume_of_exactly_what_is_waiting_and_of_nothing_is_fine(void) {
    stream_writes(10u);

    TEST_ASSERT_TRUE(dma_ring_consume(&ring, 0u));
    TEST_ASSERT_TRUE(dma_ring_consume(&ring, 10u));
    TEST_ASSERT_EQUAL_UINT32(0u, dma_ring_available(&ring));
}

void test_consume_of_more_than_is_waiting_is_refused_and_takes_nothing(void) {
    stream_writes(10u);

    TEST_ASSERT_FALSE(dma_ring_consume(&ring, 11u));

    TEST_ASSERT_EQUAL_UINT32(10u, dma_ring_available(&ring));
}

void test_dropped_shows_that_the_run_was_overwritten_between_peek_and_consume(void) {
    uint32_t start;
    stream_writes(10u);
    const uint32_t run = dma_ring_peek(&ring, &start);
    const uint32_t dropped_at_peek = dma_ring_dropped(&ring);

    stream_writes(14u);                         // the stream laps the reader while it reads
    TEST_ASSERT_TRUE(dma_ring_consume(&ring, run));

    TEST_ASSERT_NOT_EQUAL_UINT32(dropped_at_peek, dma_ring_dropped(&ring));
}

void test_peek_and_consume_with_null_do_nothing(void) {
    uint32_t start = 0xDEADu;

    TEST_ASSERT_EQUAL_UINT32(0u, dma_ring_peek(nullptr, &start));
    TEST_ASSERT_EQUAL_UINT32(0u, dma_ring_peek(&ring, nullptr));
    TEST_ASSERT_FALSE(dma_ring_consume(nullptr, 1u));
    TEST_ASSERT_EQUAL_UINT32(0u, dma_ring_dropped(nullptr));
}

/* ---- the run ------------------------------------------------------------- */

static void run_init_tests(void) {
    RUN_TEST(test_init_binds_the_stream_and_starts_every_count_at_0);
    RUN_TEST(test_init_again_starts_over);
    RUN_TEST(test_init_accepts_every_power_of_two_from_2_to_32768);
    RUN_TEST(test_init_refuses_a_size_that_is_not_a_power_of_two_from_2_to_32768_and_writes_nothing);
    RUN_TEST(test_init_names_what_is_wrong_with_the_streams_config);
    RUN_TEST(test_init_reports_every_problem_at_once_and_writes_nothing);
    RUN_TEST(test_init_accepts_a_stream_that_also_watches_for_errors);
    RUN_TEST(test_init_with_null_fails);
}

static void run_irq_tests(void) {
    RUN_TEST(test_irq_a_half_transfer_adds_half_the_buffer);
    RUN_TEST(test_irq_a_transfer_complete_adds_half_the_buffer);
    RUN_TEST(test_irq_both_flags_at_once_add_two_halves);
    RUN_TEST(test_irq_returns_the_flags_it_saw_and_clears_them);
    RUN_TEST(test_irq_an_error_flag_is_returned_and_cleared_but_adds_nothing);
    RUN_TEST(test_irq_with_no_flag_does_nothing);
    RUN_TEST(test_irq_adds_up_over_several_calls);
    RUN_TEST(test_irq_with_a_null_ring_returns_0);
}

static void run_available_tests(void) {
    RUN_TEST(test_available_is_0_before_the_stream_has_written_anything);
    RUN_TEST(test_available_inside_the_first_half_is_the_position);
    RUN_TEST(test_available_after_a_half_counts_the_half_and_the_position);
    RUN_TEST(test_available_follows_the_stream_over_many_laps_when_it_is_read_in_time);
    RUN_TEST(test_available_a_full_buffer_is_not_an_overrun);
    RUN_TEST(test_available_with_the_interrupt_late_by_a_few_items_is_still_right);
    RUN_TEST(test_available_with_the_interrupt_late_by_a_whole_lap_of_both_halves_is_still_right);
    RUN_TEST(test_available_after_an_overrun_keeps_the_newest_buffer_and_counts_the_rest_as_dropped);
    RUN_TEST(test_available_after_a_big_overrun_counts_every_lost_item);
    RUN_TEST(test_available_asked_twice_does_not_count_an_overrun_twice);
    RUN_TEST(test_available_dropped_adds_up_over_several_overruns);
    RUN_TEST(test_available_works_across_the_wrap_of_the_32_bit_counts);
    RUN_TEST(test_available_reads_the_interrupts_count_before_the_position);
    RUN_TEST(test_available_with_a_null_ring_is_0);
}

static void run_read_tests(void) {
    RUN_TEST(test_peek_with_nothing_waiting_is_0_and_leaves_start_alone);
    RUN_TEST(test_peek_gives_the_waiting_run_from_the_start_of_the_buffer);
    RUN_TEST(test_peek_stops_at_the_end_of_the_buffer_and_the_rest_comes_after_consume);
    RUN_TEST(test_peek_of_less_than_the_way_to_the_end_gives_all_of_it);
    RUN_TEST(test_peek_does_not_consume);
    RUN_TEST(test_peek_after_an_overrun_starts_at_the_oldest_item_that_is_left);
    RUN_TEST(test_consume_takes_what_it_is_given);
    RUN_TEST(test_consume_of_exactly_what_is_waiting_and_of_nothing_is_fine);
    RUN_TEST(test_consume_of_more_than_is_waiting_is_refused_and_takes_nothing);
    RUN_TEST(test_dropped_shows_that_the_run_was_overwritten_between_peek_and_consume);
    RUN_TEST(test_peek_and_consume_with_null_do_nothing);
}

int main(void) {
    UNITY_BEGIN();
    run_init_tests();
    run_irq_tests();
    run_available_tests();
    run_read_tests();
    return UNITY_END();
}
