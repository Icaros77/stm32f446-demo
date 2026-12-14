//
// Tests for mic: a microphone as a stream of samples, on the scan, its timer and a ring.
//
// The real dma and dma_ring drivers run on a fake controller and a fake stream, so the counting of
// what the stream wrote is the real one. The scan (adc_dma) and the timer (timer_trigger) are
// replaced (--wrap) by recorders: what is checked here is the ORDER mic asks for things in, and what
// it does when they fail. The recorders also note the state of the ring at the moment the scan
// is started: the ring has to be back at 0 BEFORE the stream starts.
//
// The "hardware" is played by one helper:
//   stream_writes(n)   the stream writes n samples (their value is the number of the sample since
//                      the start, 1 up): NDTR moves, and each time it passes a half of the buffer the
//                      half-transfer or the transfer-complete flag is raised and the handler runs
//
// The buffer is 16 samples, so a half is 8. Stream 5 is used: its flags are in HISR (RM0390), starting at
// bit 6: TEIF bit 9 (0x200), HTIF bit 10 (0x400), TCIF bit 11 (0x800). Which stream the mic really gets
// does not matter to it.

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "mic.h"

#define BUFFER_ITEMS 16u
#define HALF         8u

#define STREAM5_TE 0x200u
#define STREAM5_HT 0x400u
#define STREAM5_TC 0x800u

static DMA_TypeDef controller;
static DMA_Stream_TypeDef fake_stream;
static Dma_t stream;
static Adc_Dma_t pair;
static Timer_Trigger_t timer;
static uint16_t buffer[BUFFER_ITEMS];
static Mic_t mic;

static uint32_t total;                      // samples the stream has written since the last start

// ---- what the recorders saw ----

typedef enum { EV_ADC_START, EV_ADC_STOP, EV_TIMER_START, EV_TIMER_STOP } EV;

static EV events[16];
static size_t event_count;

static Adc_Dma_Result_t start_result;
static Adc_Dma_Result_t stop_result;
static bool overrun_flag;
static const uint16_t *start_buffer;
static uint16_t start_items;
static uint32_t ring_consumed_at_start;
static uint32_t ring_floor_at_start;
static uint32_t ring_dropped_at_start;

static void note(const EV kind) {
    TEST_ASSERT_TRUE(event_count < sizeof events / sizeof events[0]);
    events[event_count++] = kind;
}

Adc_Dma_Result_t __wrap_adc_dma_start(Adc_Dma_t *dma, uint16_t *buf, const uint16_t items) {
    (void)dma;
    note(EV_ADC_START);
    start_buffer = buf;
    start_items = items;
    ring_consumed_at_start = mic.ring.consumed;
    ring_floor_at_start = atomic_load(&mic.ring.floor);
    ring_dropped_at_start = mic.ring.dropped;

    if (start_result.status == ADC_DMA_OK) {
        fake_stream.NDTR = items;               // what dma_start loads
        total = 0u;
        overrun_flag = false;                   // the start clears the stale flags
    }

    return start_result;
}

Adc_Dma_Result_t __wrap_adc_dma_stop(Adc_Dma_t *dma) {
    (void)dma;
    note(EV_ADC_STOP);
    return stop_result;
}

bool __wrap_adc_dma_overrun_seen(const Adc_Dma_t *dma) {
    (void)dma;
    return overrun_flag;
}

void __wrap_timer_trigger_start(Timer_Trigger_t *trigger) { (void)trigger; note(EV_TIMER_START); }
void __wrap_timer_trigger_stop(Timer_Trigger_t *trigger) { (void)trigger; note(EV_TIMER_STOP); }

// ---- the fake hardware ----

static void raise(const uint32_t flags) {
    controller.HISR |= flags;
    mic_irq(&mic);
    controller.HISR = 0u;
}

static void stream_writes(const uint32_t n) {

    for (uint32_t i = 0u; i < n; i++) {
        total++;
        buffer[(total - 1u) & (BUFFER_ITEMS - 1u)] = (uint16_t)total;
        fake_stream.NDTR = BUFFER_ITEMS - (total & (BUFFER_ITEMS - 1u));       // reloads to the size at a lap

        if (total % HALF == 0u) {
            raise(((total / HALF) & 1u) != 0u ? STREAM5_HT : STREAM5_TC);
        }
    }
}

static Dma_Config good_config(void) {
    return (Dma_Config){
        .channel = 1u,
        .direction = DMA_DIR_PERIPHERAL_TO_MEMORY,
        .circular = true,
        .priority = DMA_PRIORITY_HIGH,
        .irq = DMA_IRQ_HALF_TRANSFER | DMA_IRQ_TRANSFER_COMPLETE | DMA_IRQ_TRANSFER_ERROR,
        .data_size = DMA_SIZE_16BIT,
    };
}

static void make_stream(const Dma_Config config) {
    TEST_ASSERT_EQUAL(DMA_OK, dma_init(&stream, &controller, &fake_stream, 5u, &config).status);
}

void setUp(void) {
    memset(&controller, 0, sizeof controller);
    memset(&fake_stream, 0, sizeof fake_stream);
    memset(buffer, 0, sizeof buffer);
    memset(&mic, 0xA5, sizeof mic);
    total = 0u;
    event_count = 0u;
    start_result = (Adc_Dma_Result_t){.status = ADC_DMA_OK};
    stop_result = (Adc_Dma_Result_t){.status = ADC_DMA_OK};
    overrun_flag = false;
    start_buffer = nullptr;
    start_items = 0u;
    ring_consumed_at_start = ring_floor_at_start = ring_dropped_at_start = 0xFFFFFFFFu;

    make_stream(good_config());
    pair = (Adc_Dma_t){.adc = nullptr, .stream = &stream};
    TEST_ASSERT_EQUAL(MIC_OK, mic_init(&mic, &pair, &timer, buffer, BUFFER_ITEMS).status);
}

void tearDown(void) {}

static void expect_events(const size_t n, const EV *want) {
    TEST_ASSERT_EQUAL_UINT32((uint32_t)n, (uint32_t)event_count);

    for (size_t i = 0u; i < n; i++) {
        TEST_ASSERT_EQUAL_INT_MESSAGE(want[i], events[i], "kind of call");
    }
}

static void started(void) {
    TEST_ASSERT_EQUAL(MIC_OK, mic_start(&mic).status);
    event_count = 0u;
}

/* ---- mic_init ----------------------------------------------------------- */

void test_init_pairs_the_scan_the_timer_and_the_buffer_and_is_not_running(void) {
    Mic_t fresh;
    memset(&fresh, 0xA5, sizeof fresh);

    const Mic_Result_t result = mic_init(&fresh, &pair, &timer, buffer, BUFFER_ITEMS);

    TEST_ASSERT_EQUAL(MIC_OK, result.status);
    TEST_ASSERT_EQUAL(MIC_OP_INIT, result.operation);
    TEST_ASSERT_EQUAL_PTR(&pair, fresh.pair);
    TEST_ASSERT_EQUAL_PTR(&timer, fresh.timer);
    TEST_ASSERT_EQUAL_PTR(buffer, fresh.buffer);
    TEST_ASSERT_EQUAL_UINT16(BUFFER_ITEMS, fresh.items);
    TEST_ASSERT_FALSE(fresh.running);
    TEST_ASSERT_FALSE(atomic_load(&fresh.restart_needed));
    TEST_ASSERT_EQUAL_UINT32(0u, fresh.dropped_before);
    TEST_ASSERT_EQUAL_UINT32(0u, fresh.dma_errors);
    TEST_ASSERT_EQUAL_UINT32(0u, fresh.overruns);
    TEST_ASSERT_EQUAL_UINT32(0u, fresh.recoveries);
}

void test_init_starts_nothing(void) {
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)event_count);
}

void test_init_refuses_a_stream_a_ring_cannot_follow_and_says_what_is_wrong(void) {
    Dma_Config config = good_config();
    config.circular = false;
    make_stream(config);

    const Mic_Result_t result = mic_init(&mic, &pair, &timer, buffer, BUFFER_ITEMS);

    TEST_ASSERT_EQUAL(MIC_ERR_RING, result.status);
    TEST_ASSERT_EQUAL_UINT32(DMA_RING_BAD_NOT_CIRCULAR, result.code);
}

void test_init_refuses_a_buffer_that_is_not_a_power_of_two(void) {
    const Mic_Result_t result = mic_init(&mic, &pair, &timer, buffer, 12u);

    TEST_ASSERT_EQUAL(MIC_ERR_RING, result.status);
    TEST_ASSERT_EQUAL_UINT32(12u, result.code);
}

void test_init_that_fails_leaves_the_output_alone(void) {
    Mic_t out;
    memset(&out, 0x5A, sizeof out);
    Mic_t before;
    memcpy(&before, &out, sizeof out);

    TEST_ASSERT_EQUAL(MIC_ERR_RING, mic_init(&out, &pair, &timer, buffer, 12u).status);

    TEST_ASSERT_EQUAL_MEMORY(&before, &out, sizeof out);
}

void test_init_with_null_arguments_fails_with_null(void) {
    Adc_Dma_t no_stream = {.adc = nullptr, .stream = nullptr};

    TEST_ASSERT_EQUAL(MIC_ERR_NULL, mic_init(nullptr, &pair, &timer, buffer, BUFFER_ITEMS).status);
    TEST_ASSERT_EQUAL(MIC_ERR_NULL, mic_init(&mic, nullptr, &timer, buffer, BUFFER_ITEMS).status);
    TEST_ASSERT_EQUAL(MIC_ERR_NULL, mic_init(&mic, &no_stream, &timer, buffer, BUFFER_ITEMS).status);
    TEST_ASSERT_EQUAL(MIC_ERR_NULL, mic_init(&mic, &pair, nullptr, buffer, BUFFER_ITEMS).status);
    TEST_ASSERT_EQUAL(MIC_ERR_NULL, mic_init(&mic, &pair, &timer, nullptr, BUFFER_ITEMS).status);
}

/* ---- mic_start and mic_stop --------------------------------------------- */

void test_start_starts_the_scan_and_then_the_timer(void) {
    const Mic_Result_t result = mic_start(&mic);

    TEST_ASSERT_EQUAL(MIC_OK, result.status);
    TEST_ASSERT_EQUAL(MIC_OP_START, result.operation);
    expect_events(2u, (EV[]){EV_ADC_START, EV_TIMER_START});
    TEST_ASSERT_TRUE(mic.running);
}

void test_start_gives_the_scan_the_buffer_and_its_size(void) {
    TEST_ASSERT_EQUAL(MIC_OK, mic_start(&mic).status);

    TEST_ASSERT_EQUAL_PTR(buffer, start_buffer);
    TEST_ASSERT_EQUAL_UINT16(BUFFER_ITEMS, start_items);
}

void test_start_has_the_ring_back_at_zero_before_the_stream_starts(void) {
    started();
    stream_writes(20u);                                  // a lap: the ring has counts and has dropped
    TEST_ASSERT_EQUAL_UINT32(16u, mic_available(&mic));
    TEST_ASSERT_EQUAL(MIC_OK, mic_stop(&mic).status);

    TEST_ASSERT_EQUAL(MIC_OK, mic_start(&mic).status);

    TEST_ASSERT_EQUAL_UINT32(0u, ring_consumed_at_start);
    TEST_ASSERT_EQUAL_UINT32(0u, ring_floor_at_start);
    TEST_ASSERT_EQUAL_UINT32(0u, ring_dropped_at_start);
}

void test_start_while_running_is_refused_and_does_nothing(void) {
    started();

    const Mic_Result_t result = mic_start(&mic);

    TEST_ASSERT_EQUAL(MIC_ERR_RUNNING, result.status);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)event_count);
}

void test_start_when_the_scan_refuses_carries_its_status_and_leaves_the_timer_stopped(void) {
    start_result = (Adc_Dma_Result_t){.status = ADC_DMA_ERR_BUSY};

    const Mic_Result_t result = mic_start(&mic);

    TEST_ASSERT_EQUAL(MIC_ERR_ADC_DMA, result.status);
    TEST_ASSERT_EQUAL_UINT32(ADC_DMA_ERR_BUSY, result.code);
    expect_events(1u, (EV[]){EV_ADC_START});
    TEST_ASSERT_FALSE(mic.running);
}

void test_start_can_be_tried_again_after_a_refusal(void) {
    start_result = (Adc_Dma_Result_t){.status = ADC_DMA_ERR_BUSY};
    TEST_ASSERT_EQUAL(MIC_ERR_ADC_DMA, mic_start(&mic).status);
    start_result = (Adc_Dma_Result_t){.status = ADC_DMA_OK};

    TEST_ASSERT_EQUAL(MIC_OK, mic_start(&mic).status);

    TEST_ASSERT_TRUE(mic.running);
}

void test_start_with_null_fails_with_null(void) {
    TEST_ASSERT_EQUAL(MIC_ERR_NULL, mic_start(nullptr).status);
}

void test_stop_stops_the_timer_first_and_then_the_scan(void) {
    started();

    const Mic_Result_t result = mic_stop(&mic);

    TEST_ASSERT_EQUAL(MIC_OK, result.status);
    TEST_ASSERT_EQUAL(MIC_OP_STOP, result.operation);
    expect_events(2u, (EV[]){EV_TIMER_STOP, EV_ADC_STOP});
    TEST_ASSERT_FALSE(mic.running);
}

void test_stop_when_not_running_is_fine_and_does_nothing(void) {
    TEST_ASSERT_EQUAL(MIC_OK, mic_stop(&mic).status);

    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)event_count);
}

void test_stop_when_the_stream_does_not_stop_reports_it_and_stays_running(void) {
    started();
    stop_result = (Adc_Dma_Result_t){.status = ADC_DMA_ERR_DMA, .code = DMA_ERR_TIMEOUT};

    const Mic_Result_t result = mic_stop(&mic);

    TEST_ASSERT_EQUAL(MIC_ERR_ADC_DMA, result.status);
    TEST_ASSERT_EQUAL_UINT32(ADC_DMA_ERR_DMA, result.code);
    TEST_ASSERT_TRUE(mic.running);

    stop_result = (Adc_Dma_Result_t){.status = ADC_DMA_OK};
    TEST_ASSERT_EQUAL(MIC_OK, mic_stop(&mic).status);
    TEST_ASSERT_FALSE(mic.running);
}

void test_stop_with_null_fails_with_null(void) {
    TEST_ASSERT_EQUAL(MIC_ERR_NULL, mic_stop(nullptr).status);
}

/* ---- mic_irq ------------------------------------------------------------ */

void test_the_interrupt_counts_the_halves_the_stream_finishes(void) {
    started();

    stream_writes(HALF);
    TEST_ASSERT_EQUAL_UINT32(8u, mic_available(&mic));

    stream_writes(HALF);
    TEST_ASSERT_EQUAL_UINT32(16u, mic_available(&mic));
}

void test_a_stream_error_is_counted_and_asks_for_a_restart(void) {
    started();

    raise(STREAM5_TE);

    TEST_ASSERT_EQUAL_UINT32(1u, mic.dma_errors);
    TEST_ASSERT_TRUE(atomic_load(&mic.restart_needed));
}

void test_a_half_or_a_full_transfer_alone_is_not_an_error(void) {
    started();

    raise(STREAM5_HT);
    raise(STREAM5_TC);

    TEST_ASSERT_EQUAL_UINT32(0u, mic.dma_errors);
    TEST_ASSERT_FALSE(atomic_load(&mic.restart_needed));
}

void test_the_interrupt_with_null_does_nothing(void) {
    mic_irq(nullptr);
}

/* ---- mic_service -------------------------------------------------------- */

void test_service_with_nothing_to_do_does_nothing(void) {
    started();
    stream_writes(5u);

    const Mic_Result_t result = mic_service(&mic);

    TEST_ASSERT_EQUAL(MIC_OK, result.status);
    TEST_ASSERT_EQUAL(MIC_OP_SERVICE, result.operation);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)event_count);
}

void test_service_when_not_running_does_nothing_even_with_an_overrun_showing(void) {
    overrun_flag = true;

    TEST_ASSERT_EQUAL(MIC_OK, mic_service(&mic).status);

    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)event_count);
}

void test_service_after_an_overrun_stops_everything_then_starts_it_again_in_order(void) {
    started();
    overrun_flag = true;

    const Mic_Result_t result = mic_service(&mic);

    TEST_ASSERT_EQUAL(MIC_OK, result.status);
    expect_events(4u, (EV[]){EV_TIMER_STOP, EV_ADC_STOP, EV_ADC_START, EV_TIMER_START});
    TEST_ASSERT_TRUE(mic.running);
}

void test_service_has_the_ring_back_at_zero_before_the_stream_starts_again(void) {
    started();
    stream_writes(12u);
    overrun_flag = true;

    TEST_ASSERT_EQUAL(MIC_OK, mic_service(&mic).status);

    TEST_ASSERT_EQUAL_UINT32(0u, ring_consumed_at_start);
    TEST_ASSERT_EQUAL_UINT32(0u, ring_floor_at_start);
    TEST_ASSERT_EQUAL_UINT32(0u, ring_dropped_at_start);
    TEST_ASSERT_EQUAL_UINT32(0u, mic_available(&mic));
}

void test_service_counts_an_overrun_and_the_restart(void) {
    started();
    overrun_flag = true;

    TEST_ASSERT_EQUAL(MIC_OK, mic_service(&mic).status);

    Mic_Stats_t stats;
    mic_stats(&mic, &stats);
    TEST_ASSERT_EQUAL_UINT32(1u, stats.overruns);
    TEST_ASSERT_EQUAL_UINT32(1u, stats.recoveries);
    TEST_ASSERT_EQUAL_UINT32(0u, stats.dma_errors);
}

void test_service_after_a_stream_error_restarts_without_counting_an_overrun(void) {
    started();
    raise(STREAM5_TE);

    TEST_ASSERT_EQUAL(MIC_OK, mic_service(&mic).status);

    Mic_Stats_t stats;
    mic_stats(&mic, &stats);
    expect_events(4u, (EV[]){EV_TIMER_STOP, EV_ADC_STOP, EV_ADC_START, EV_TIMER_START});
    TEST_ASSERT_EQUAL_UINT32(0u, stats.overruns);
    TEST_ASSERT_EQUAL_UINT32(1u, stats.dma_errors);
    TEST_ASSERT_EQUAL_UINT32(1u, stats.recoveries);
    TEST_ASSERT_FALSE(atomic_load(&mic.restart_needed));
}

void test_service_with_both_an_overrun_and_a_stream_error_restarts_once(void) {
    started();
    raise(STREAM5_TE);
    overrun_flag = true;

    TEST_ASSERT_EQUAL(MIC_OK, mic_service(&mic).status);

    Mic_Stats_t stats;
    mic_stats(&mic, &stats);
    TEST_ASSERT_EQUAL_UINT32(1u, stats.recoveries);
    TEST_ASSERT_EQUAL_UINT32(1u, stats.overruns);
    TEST_ASSERT_EQUAL_UINT32(1u, stats.dma_errors);
    expect_events(4u, (EV[]){EV_TIMER_STOP, EV_ADC_STOP, EV_ADC_START, EV_TIMER_START});
}

void test_service_again_after_the_restart_has_nothing_left_to_do(void) {
    started();
    overrun_flag = true;
    TEST_ASSERT_EQUAL(MIC_OK, mic_service(&mic).status);
    event_count = 0u;

    TEST_ASSERT_EQUAL(MIC_OK, mic_service(&mic).status);

    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)event_count);
}

void test_service_counts_what_was_waiting_and_what_was_lost_to_laps_as_dropped(void) {
    started();
    stream_writes(20u);                                  // a lap: 4 lost, 16 waiting
    overrun_flag = true;

    TEST_ASSERT_EQUAL(MIC_OK, mic_service(&mic).status);

    Mic_Stats_t stats;
    mic_stats(&mic, &stats);
    TEST_ASSERT_EQUAL_UINT32(20u, stats.dropped);
}

void test_the_dropped_total_keeps_growing_across_restarts(void) {
    started();
    stream_writes(5u);
    overrun_flag = true;
    TEST_ASSERT_EQUAL(MIC_OK, mic_service(&mic).status);          // 5 were waiting
    stream_writes(20u);                                           // 4 lost to a lap in the new run
    Mic_Stats_t stats;
    mic_stats(&mic, &stats);
    TEST_ASSERT_EQUAL_UINT32(5u, stats.dropped);                  // not settled until it is read
    TEST_ASSERT_EQUAL_UINT32(16u, mic_available(&mic));

    mic_stats(&mic, &stats);

    TEST_ASSERT_EQUAL_UINT32(9u, stats.dropped);
}

void test_the_dropped_total_of_the_first_restart_is_still_there_after_the_second(void) {
    started();
    stream_writes(5u);
    overrun_flag = true;
    TEST_ASSERT_EQUAL(MIC_OK, mic_service(&mic).status);          // 5 gone with the first restart
    stream_writes(3u);
    overrun_flag = true;

    TEST_ASSERT_EQUAL(MIC_OK, mic_service(&mic).status);          // 3 more with the second

    Mic_Stats_t stats;
    mic_stats(&mic, &stats);
    TEST_ASSERT_EQUAL_UINT32(8u, stats.dropped);
    TEST_ASSERT_EQUAL_UINT32(2u, stats.recoveries);
}

void test_the_samples_after_a_restart_are_the_new_ones_from_the_first_slot(void) {
    started();
    stream_writes(5u);
    overrun_flag = true;
    TEST_ASSERT_EQUAL(MIC_OK, mic_service(&mic).status);

    stream_writes(HALF);

    uint16_t out[8] = {0};
    TEST_ASSERT_EQUAL_UINT32(8u, (uint32_t)mic_read(&mic, out, 8u));
    const uint16_t want[8] = {1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u};
    TEST_ASSERT_EQUAL_UINT16_ARRAY(want, out, 8u);
}

void test_service_when_the_stream_does_not_stop_reports_it_and_tries_again_next_time(void) {
    started();
    raise(STREAM5_TE);                                   // an error, not an overrun: nothing but the mic remembers it
    stop_result = (Adc_Dma_Result_t){.status = ADC_DMA_ERR_DMA, .code = DMA_ERR_TIMEOUT};

    const Mic_Result_t result = mic_service(&mic);

    TEST_ASSERT_EQUAL(MIC_ERR_ADC_DMA, result.status);
    TEST_ASSERT_EQUAL(MIC_OP_SERVICE, result.operation);
    TEST_ASSERT_TRUE(mic.running);
    expect_events(2u, (EV[]){EV_TIMER_STOP, EV_ADC_STOP});            // it did not start anything
    Mic_Stats_t stats;
    mic_stats(&mic, &stats);
    TEST_ASSERT_EQUAL_UINT32(0u, stats.recoveries);

    stop_result = (Adc_Dma_Result_t){.status = ADC_DMA_OK};
    event_count = 0u;
    TEST_ASSERT_EQUAL(MIC_OK, mic_service(&mic).status);
    expect_events(4u, (EV[]){EV_TIMER_STOP, EV_ADC_STOP, EV_ADC_START, EV_TIMER_START});
    mic_stats(&mic, &stats);
    TEST_ASSERT_EQUAL_UINT32(1u, stats.recoveries);
}

void test_service_when_it_cannot_start_again_leaves_the_mic_stopped_and_mic_start_can_retry(void) {
    started();
    overrun_flag = true;
    start_result = (Adc_Dma_Result_t){.status = ADC_DMA_ERR_BUSY};

    const Mic_Result_t result = mic_service(&mic);

    TEST_ASSERT_EQUAL(MIC_ERR_ADC_DMA, result.status);
    TEST_ASSERT_EQUAL(MIC_OP_SERVICE, result.operation);
    TEST_ASSERT_EQUAL_UINT32(ADC_DMA_ERR_BUSY, result.code);
    TEST_ASSERT_FALSE(mic.running);

    start_result = (Adc_Dma_Result_t){.status = ADC_DMA_OK};
    TEST_ASSERT_EQUAL(MIC_OK, mic_start(&mic).status);
    TEST_ASSERT_TRUE(mic.running);
}

void test_service_with_null_fails_with_null(void) {
    TEST_ASSERT_EQUAL(MIC_ERR_NULL, mic_service(nullptr).status);
}

/* ---- mic_read and mic_available ------------------------------------------ */

void test_read_gives_the_samples_in_the_order_they_were_taken(void) {
    started();
    stream_writes(HALF + 4u);                            // 12 written: one half finished, 4 into the next

    uint16_t out[16] = {0};
    TEST_ASSERT_EQUAL_UINT32(12u, (uint32_t)mic_read(&mic, out, 16u));     // the position says how far, not only the halves

    const uint16_t want[12] = {1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u, 11u, 12u};
    TEST_ASSERT_EQUAL_UINT16_ARRAY(want, out, 12u);
}

void test_read_marks_what_it_gave_as_read(void) {
    started();
    stream_writes(HALF);
    uint16_t out[16];

    TEST_ASSERT_EQUAL_UINT32(8u, (uint32_t)mic_read(&mic, out, 16u));

    TEST_ASSERT_EQUAL_UINT32(0u, mic_available(&mic));
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)mic_read(&mic, out, 16u));
}

void test_read_stops_at_the_size_it_is_given_and_the_rest_waits(void) {
    started();
    stream_writes(HALF + HALF);
    uint16_t out[16];

    TEST_ASSERT_EQUAL_UINT32(4u, (uint32_t)mic_read(&mic, out, 4u));
    TEST_ASSERT_EQUAL_UINT16(4u, out[3]);

    TEST_ASSERT_EQUAL_UINT32(12u, mic_available(&mic));
    TEST_ASSERT_EQUAL_UINT32(12u, (uint32_t)mic_read(&mic, out, 16u));
    TEST_ASSERT_EQUAL_UINT16(5u, out[0]);
    TEST_ASSERT_EQUAL_UINT16(16u, out[11]);
}

void test_read_across_the_end_of_the_buffer_is_still_in_order(void) {
    started();
    stream_writes(HALF + HALF);
    uint16_t out[16];
    TEST_ASSERT_EQUAL_UINT32(12u, (uint32_t)mic_read(&mic, out, 12u));      // the reader is at 12 now
    stream_writes(HALF + HALF);                                             // 16 more: wraps the buffer

    TEST_ASSERT_EQUAL_UINT32(16u, (uint32_t)mic_read(&mic, out, 16u));

    for (uint16_t i = 0u; i < 16u; i++) {
        TEST_ASSERT_EQUAL_UINT16((uint16_t)(17u + i), out[i]);
    }
}

void test_read_with_nothing_waiting_gives_nothing_and_leaves_the_output_alone(void) {
    started();
    uint16_t out[4] = {7u, 7u, 7u, 7u};

    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)mic_read(&mic, out, 4u));

    TEST_ASSERT_EQUAL_UINT16(7u, out[0]);
}

void test_read_with_null_gives_nothing(void) {
    uint16_t out[4];

    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)mic_read(nullptr, out, 4u));
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)mic_read(&mic, nullptr, 4u));
    TEST_ASSERT_EQUAL_UINT32(0u, mic_available(nullptr));
}

/* ---- mic_stats ---------------------------------------------------------- */

void test_stats_are_all_zero_at_first(void) {
    Mic_Stats_t stats;
    memset(&stats, 0xA5, sizeof stats);

    mic_stats(&mic, &stats);

    TEST_ASSERT_EQUAL_UINT32(0u, stats.dropped);
    TEST_ASSERT_EQUAL_UINT32(0u, stats.dma_errors);
    TEST_ASSERT_EQUAL_UINT32(0u, stats.overruns);
    TEST_ASSERT_EQUAL_UINT32(0u, stats.recoveries);
}

void test_stats_with_null_leaves_the_output_alone(void) {
    Mic_Stats_t stats;
    memset(&stats, 0x5A, sizeof stats);
    Mic_Stats_t before;
    memcpy(&before, &stats, sizeof stats);

    mic_stats(nullptr, &stats);
    mic_stats(&mic, nullptr);

    TEST_ASSERT_EQUAL_MEMORY(&before, &stats, sizeof stats);
}

static void run_init_start_stop_tests(void) {
    RUN_TEST(test_init_pairs_the_scan_the_timer_and_the_buffer_and_is_not_running);
    RUN_TEST(test_init_starts_nothing);
    RUN_TEST(test_init_refuses_a_stream_a_ring_cannot_follow_and_says_what_is_wrong);
    RUN_TEST(test_init_refuses_a_buffer_that_is_not_a_power_of_two);
    RUN_TEST(test_init_that_fails_leaves_the_output_alone);
    RUN_TEST(test_init_with_null_arguments_fails_with_null);
    RUN_TEST(test_start_starts_the_scan_and_then_the_timer);
    RUN_TEST(test_start_gives_the_scan_the_buffer_and_its_size);
    RUN_TEST(test_start_has_the_ring_back_at_zero_before_the_stream_starts);
    RUN_TEST(test_start_while_running_is_refused_and_does_nothing);
    RUN_TEST(test_start_when_the_scan_refuses_carries_its_status_and_leaves_the_timer_stopped);
    RUN_TEST(test_start_can_be_tried_again_after_a_refusal);
    RUN_TEST(test_start_with_null_fails_with_null);
    RUN_TEST(test_stop_stops_the_timer_first_and_then_the_scan);
    RUN_TEST(test_stop_when_not_running_is_fine_and_does_nothing);
    RUN_TEST(test_stop_when_the_stream_does_not_stop_reports_it_and_stays_running);
    RUN_TEST(test_stop_with_null_fails_with_null);
}

static void run_irq_and_service_tests(void) {
    RUN_TEST(test_the_interrupt_counts_the_halves_the_stream_finishes);
    RUN_TEST(test_a_stream_error_is_counted_and_asks_for_a_restart);
    RUN_TEST(test_a_half_or_a_full_transfer_alone_is_not_an_error);
    RUN_TEST(test_the_interrupt_with_null_does_nothing);
    RUN_TEST(test_service_with_nothing_to_do_does_nothing);
    RUN_TEST(test_service_when_not_running_does_nothing_even_with_an_overrun_showing);
    RUN_TEST(test_service_after_an_overrun_stops_everything_then_starts_it_again_in_order);
    RUN_TEST(test_service_has_the_ring_back_at_zero_before_the_stream_starts_again);
    RUN_TEST(test_service_counts_an_overrun_and_the_restart);
    RUN_TEST(test_service_after_a_stream_error_restarts_without_counting_an_overrun);
    RUN_TEST(test_service_with_both_an_overrun_and_a_stream_error_restarts_once);
    RUN_TEST(test_service_again_after_the_restart_has_nothing_left_to_do);
    RUN_TEST(test_service_counts_what_was_waiting_and_what_was_lost_to_laps_as_dropped);
    RUN_TEST(test_the_dropped_total_keeps_growing_across_restarts);
    RUN_TEST(test_the_dropped_total_of_the_first_restart_is_still_there_after_the_second);
    RUN_TEST(test_the_samples_after_a_restart_are_the_new_ones_from_the_first_slot);
    RUN_TEST(test_service_when_the_stream_does_not_stop_reports_it_and_tries_again_next_time);
    RUN_TEST(test_service_when_it_cannot_start_again_leaves_the_mic_stopped_and_mic_start_can_retry);
    RUN_TEST(test_service_with_null_fails_with_null);
}

static void run_read_and_stats_tests(void) {
    RUN_TEST(test_read_gives_the_samples_in_the_order_they_were_taken);
    RUN_TEST(test_read_marks_what_it_gave_as_read);
    RUN_TEST(test_read_stops_at_the_size_it_is_given_and_the_rest_waits);
    RUN_TEST(test_read_across_the_end_of_the_buffer_is_still_in_order);
    RUN_TEST(test_read_with_nothing_waiting_gives_nothing_and_leaves_the_output_alone);
    RUN_TEST(test_read_with_null_gives_nothing);
    RUN_TEST(test_stats_are_all_zero_at_first);
    RUN_TEST(test_stats_with_null_leaves_the_output_alone);
}

int main(void) {
    UNITY_BEGIN();

    run_init_start_stop_tests();
    run_irq_and_service_tests();
    run_read_and_stats_tests();

    return UNITY_END();
}
