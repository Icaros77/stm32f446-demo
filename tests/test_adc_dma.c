//
// Tests for adc_dma: an ADC paired with the DMA stream that empties its data register.
//
// The real adc and dma drivers run here, on fake registers (one ADC, one DMA controller and one
// stream), so what is checked is what the pair really does to the hardware. The order is the point
// of this module, and a fake register cannot say when it was written, so two calls are replaced
// (--wrap) by versions that note what the ADC's CR2 and SR held at that moment:
//   dma_start        the stream has to be started BEFORE the ADC raises its requests
//   adc_trigger_arm  and the requests have to be up BEFORE the trigger is armed: a conversion made
//                    with the requests still off would leave its result in DR with nobody asked to
//                    take it, and the next one would overrun
//   common_wait_for  the stop of a stream waits for EN to read 0, and by then the trigger has to be
//                    off already (no new conversion) while the requests are still up: they go down
//                    only after the stream has stopped
//
// Expected values are worked out from the reference manual (RM0390), not taken from the driver:
//   ADC CR2: DMA bit 8 (0x100), DDS bit 9 (0x200), EXTSEL bits 27:24 (TIM8 TRGO 0x0E000000),
//            EXTEN bits 29:28 (rising 0x10000000)
//   ADC SR : EOC bit 1 (0x02), OVR bit 5 (0x20); the flags clear by writing 0, so clearing both
//            writes 0xFFFFFFDD
//   DMA stream CR: EN bit 0 (0x1)

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "adc_dma.h"

#define CR2_DMA        0x00000100u
#define CR2_DDS        0x00000200u
#define CR2_REQUESTS   (CR2_DMA | CR2_DDS)
#define CR2_EXTEN_MASK 0x30000000u
#define CR2_EXTEN_RISE 0x10000000u
#define SR_EOC         0x02u
#define SR_OVR         0x20u
#define SR_BOTH_CLEARED 0xFFFFFFDDu

#define BUFFER_ITEMS 64u

static ADC_TypeDef regs;
static ADC_Common_TypeDef common;
static DMA_TypeDef controller;
static DMA_Stream_TypeDef fake_stream;

static Adc_t adc;
static Dma_t stream;
static Adc_Dma_t pair;

static uint16_t buffer[BUFFER_ITEMS];

// ---- what the wrapped calls saw ----

static uint32_t start_calls;
static uintptr_t start_peripheral[2];
static const uint16_t *start_memory[2];
static uint16_t start_count[2];
static uint32_t cr2_at_start[2];
static uint32_t sr_at_start[2];
static Dma_Result_t start_refusal;              // .status != DMA_OK makes dma_start refuse
static uint32_t refuse_from_call;               // the call (0 based) the refusal starts at

static uint32_t arm_calls;
static uint32_t cr2_at_arm;

static uint32_t wait_calls;
static uint32_t cr2_at_wait;
static bool wait_result;

Dma_Result_t __real_dma_start(Dma_t *, uintptr_t, void *, uint16_t);

Dma_Result_t __wrap_dma_start(Dma_t *dma, const uintptr_t peripheral, void *memory, const uint16_t count) {
    const uint32_t call = start_calls < 2u ? start_calls : 1u;

    start_peripheral[call] = peripheral;
    start_memory[call] = memory;
    start_count[call] = count;
    cr2_at_start[call] = regs.CR2;
    sr_at_start[call] = regs.SR;
    start_calls++;

    if (start_refusal.status != DMA_OK && start_calls > refuse_from_call) {
        return start_refusal;
    }

    return __real_dma_start(dma, peripheral, memory, count);
}

void __real_adc_trigger_arm(Adc_t *);

void __wrap_adc_trigger_arm(Adc_t *adc) {
    cr2_at_arm = regs.CR2;
    arm_calls++;
    __real_adc_trigger_arm(adc);
}

bool __wrap_common_wait_for(
    const volatile uint32_t *reg, const uint32_t mask, const uint32_t value, const uint32_t countdown
) {
    (void)reg; (void)mask; (void)value; (void)countdown;

    cr2_at_wait = regs.CR2;
    wait_calls++;

    return wait_result;
}

static Dma_Config good_config(void) {
    return (Dma_Config){
        .channel = 0u,
        .direction = DMA_DIR_PERIPHERAL_TO_MEMORY,
        .circular = true,
        .priority = DMA_PRIORITY_HIGH,
        .irq = DMA_IRQ_HALF_TRANSFER | DMA_IRQ_TRANSFER_COMPLETE,
        .data_size = DMA_SIZE_16BIT,
    };
}

static void make_stream(const Dma_Config config) {
    TEST_ASSERT_EQUAL(DMA_OK, dma_init(&stream, &controller, &fake_stream, 0u, &config).status);
}

static void set_sequence(const uint8_t *channels, const uint8_t count) {
    TEST_ASSERT_EQUAL(ADC_OK, adc_sequence(&adc, channels, count).status);
}

static void set_mic_sequence(void) {
    const uint8_t mic[] = {4u};

    set_sequence(mic, 1u);
}

// the whole setup of a running scan: a sequence, a trigger, a stream, started
static void start_scan(void) {
    set_mic_sequence();
    TEST_ASSERT_EQUAL(ADC_OK, adc_scan_config(&adc, ADC_TRIGGER_TIM8_TRGO).status);
    TEST_ASSERT_EQUAL(ADC_DMA_OK, adc_dma_start(&pair, buffer, BUFFER_ITEMS).status);
}

void setUp(void) {
    memset(&regs, 0, sizeof regs);
    memset(&common, 0, sizeof common);
    memset(&controller, 0, sizeof controller);
    memset(&fake_stream, 0, sizeof fake_stream);
    memset(buffer, 0, sizeof buffer);
    adc = (Adc_t){.regs = &regs, .common = &common, .pclk2_hz = 90000000u};

    start_calls = 0u;
    memset(start_peripheral, 0, sizeof start_peripheral);
    memset(start_memory, 0, sizeof start_memory);
    memset(start_count, 0, sizeof start_count);
    cr2_at_start[0] = cr2_at_start[1] = 0xFFFFFFFFu;
    sr_at_start[0] = sr_at_start[1] = 0xFFFFFFFFu;
    start_refusal = (Dma_Result_t){.status = DMA_OK};
    refuse_from_call = 0u;
    arm_calls = 0u;
    cr2_at_arm = 0xFFFFFFFFu;
    wait_calls = 0u;
    cr2_at_wait = 0xFFFFFFFFu;
    wait_result = true;

    make_stream(good_config());
    TEST_ASSERT_EQUAL(ADC_DMA_OK, adc_dma_init(&pair, &adc, &stream).status);
}

void tearDown(void) {}

/* ---- adc_dma_init ----------------------------------------------------- */

void test_init_pairs_the_adc_with_the_stream(void) {
    Adc_Dma_t out = {0};

    const Adc_Dma_Result_t result = adc_dma_init(&out, &adc, &stream);

    TEST_ASSERT_EQUAL(ADC_DMA_OK, result.status);
    TEST_ASSERT_EQUAL(ADC_DMA_OP_INIT, result.operation);
    TEST_ASSERT_EQUAL_PTR(&adc, out.adc);
    TEST_ASSERT_EQUAL_PTR(&stream, out.stream);
    TEST_ASSERT_NULL(out.buffer);
    TEST_ASSERT_EQUAL_UINT16(0u, out.items);
}

void test_init_starts_nothing_and_touches_no_register(void) {
    ADC_TypeDef adc_before;
    DMA_Stream_TypeDef stream_before;
    memcpy(&adc_before, &regs, sizeof regs);
    memcpy(&stream_before, &fake_stream, sizeof fake_stream);

    TEST_ASSERT_EQUAL(ADC_DMA_OK, adc_dma_init(&pair, &adc, &stream).status);

    TEST_ASSERT_EQUAL_MEMORY(&adc_before, &regs, sizeof regs);
    TEST_ASSERT_EQUAL_MEMORY(&stream_before, &fake_stream, sizeof fake_stream);
    TEST_ASSERT_EQUAL_UINT32(0u, start_calls);
}

void test_init_refuses_a_stream_that_does_not_write_memory(void) {
    Dma_Config config = good_config();
    config.direction = DMA_DIR_MEMORY_TO_PERIPHERAL;
    make_stream(config);

    const Adc_Dma_Result_t result = adc_dma_init(&pair, &adc, &stream);

    TEST_ASSERT_EQUAL(ADC_DMA_ERR_CONFIG, result.status);
    TEST_ASSERT_EQUAL_UINT32(ADC_DMA_BAD_DIRECTION, result.code);
}

void test_init_refuses_a_stream_that_does_not_wrap_around(void) {
    Dma_Config config = good_config();
    config.circular = false;
    make_stream(config);

    const Adc_Dma_Result_t result = adc_dma_init(&pair, &adc, &stream);

    TEST_ASSERT_EQUAL(ADC_DMA_ERR_CONFIG, result.status);
    TEST_ASSERT_EQUAL_UINT32(ADC_DMA_BAD_NOT_CIRCULAR, result.code);
}

void test_init_refuses_items_that_are_not_16_bit(void) {
    Dma_Config config = good_config();
    config.data_size = DMA_SIZE_8BIT;
    make_stream(config);
    TEST_ASSERT_EQUAL_UINT32(ADC_DMA_BAD_ITEM_SIZE, adc_dma_init(&pair, &adc, &stream).code);

    config.data_size = DMA_SIZE_32BIT;
    make_stream(config);
    TEST_ASSERT_EQUAL(ADC_DMA_ERR_CONFIG, adc_dma_init(&pair, &adc, &stream).status);
    TEST_ASSERT_EQUAL_UINT32(ADC_DMA_BAD_ITEM_SIZE, adc_dma_init(&pair, &adc, &stream).code);
}

void test_init_reports_everything_wrong_with_the_stream_at_once(void) {
    const Dma_Config config = {
        .channel = 0u, .direction = DMA_DIR_MEMORY_TO_PERIPHERAL, .circular = false,
        .priority = DMA_PRIORITY_LOW, .irq = 0u, .data_size = DMA_SIZE_8BIT,
    };
    make_stream(config);

    const Adc_Dma_Result_t result = adc_dma_init(&pair, &adc, &stream);

    TEST_ASSERT_EQUAL(ADC_DMA_ERR_CONFIG, result.status);
    TEST_ASSERT_EQUAL_UINT32(ADC_DMA_BAD_DIRECTION | ADC_DMA_BAD_NOT_CIRCULAR | ADC_DMA_BAD_ITEM_SIZE, result.code);
}

void test_init_that_fails_leaves_the_output_alone(void) {
    Dma_Config config = good_config();
    config.circular = false;
    make_stream(config);
    Adc_Dma_t out = {.adc = (Adc_t *)0x1234, .stream = (Dma_t *)0x5678, .items = 9u};

    TEST_ASSERT_EQUAL(ADC_DMA_ERR_CONFIG, adc_dma_init(&out, &adc, &stream).status);

    TEST_ASSERT_EQUAL_PTR(0x1234, out.adc);
    TEST_ASSERT_EQUAL_PTR(0x5678, out.stream);
    TEST_ASSERT_EQUAL_UINT16(9u, out.items);
}

void test_init_with_null_fails_with_null(void) {
    TEST_ASSERT_EQUAL(ADC_DMA_ERR_NULL, adc_dma_init(nullptr, &adc, &stream).status);
    TEST_ASSERT_EQUAL(ADC_DMA_ERR_NULL, adc_dma_init(&pair, nullptr, &stream).status);
    TEST_ASSERT_EQUAL(ADC_DMA_ERR_NULL, adc_dma_init(&pair, &adc, nullptr).status);
}

/* ---- adc_dma_start ---------------------------------------------------- */

void test_start_gives_the_stream_the_data_register_the_buffer_and_the_count(void) {
    set_mic_sequence();

    const Adc_Dma_Result_t result = adc_dma_start(&pair, buffer, BUFFER_ITEMS);

    TEST_ASSERT_EQUAL(ADC_DMA_OK, result.status);
    TEST_ASSERT_EQUAL(ADC_DMA_OP_START, result.operation);
    TEST_ASSERT_EQUAL_UINT32(1u, start_calls);
    TEST_ASSERT_EQUAL_UINT((uintptr_t)&regs.DR, start_peripheral[0]);
    TEST_ASSERT_EQUAL_PTR(buffer, start_memory[0]);
    TEST_ASSERT_EQUAL_UINT16(BUFFER_ITEMS, start_count[0]);
    TEST_ASSERT_TRUE(dma_is_running(&stream));
}

void test_start_turns_on_the_requests_and_arms_the_trigger(void) {
    set_mic_sequence();
    TEST_ASSERT_EQUAL(ADC_OK, adc_scan_config(&adc, ADC_TRIGGER_TIM8_TRGO).status);

    TEST_ASSERT_EQUAL(ADC_DMA_OK, adc_dma_start(&pair, buffer, BUFFER_ITEMS).status);

    TEST_ASSERT_EQUAL_HEX32(CR2_REQUESTS, regs.CR2 & CR2_REQUESTS);
    TEST_ASSERT_EQUAL_HEX32(CR2_EXTEN_RISE, regs.CR2 & CR2_EXTEN_MASK);
}

void test_start_with_the_software_trigger_turns_on_the_requests_and_arms_nothing(void) {
    set_mic_sequence();
    TEST_ASSERT_EQUAL(ADC_OK, adc_scan_config(&adc, ADC_TRIGGER_SOFTWARE).status);

    TEST_ASSERT_EQUAL(ADC_DMA_OK, adc_dma_start(&pair, buffer, BUFFER_ITEMS).status);

    TEST_ASSERT_EQUAL_HEX32(CR2_REQUESTS, regs.CR2 & CR2_REQUESTS);
    TEST_ASSERT_EQUAL_HEX32(0u, regs.CR2 & CR2_EXTEN_MASK);
}

void test_start_starts_the_stream_before_the_requests_and_the_trigger(void) {
    set_mic_sequence();
    TEST_ASSERT_EQUAL(ADC_OK, adc_scan_config(&adc, ADC_TRIGGER_TIM8_TRGO).status);

    TEST_ASSERT_EQUAL(ADC_DMA_OK, adc_dma_start(&pair, buffer, BUFFER_ITEMS).status);

    TEST_ASSERT_EQUAL_HEX32(0u, cr2_at_start[0] & CR2_REQUESTS);
    TEST_ASSERT_EQUAL_HEX32(0u, cr2_at_start[0] & CR2_EXTEN_MASK);
}

void test_start_arms_the_trigger_last_when_the_requests_are_already_up(void) {
    set_mic_sequence();
    TEST_ASSERT_EQUAL(ADC_OK, adc_scan_config(&adc, ADC_TRIGGER_TIM8_TRGO).status);

    TEST_ASSERT_EQUAL(ADC_DMA_OK, adc_dma_start(&pair, buffer, BUFFER_ITEMS).status);

    TEST_ASSERT_EQUAL_UINT32(1u, arm_calls);
    TEST_ASSERT_EQUAL_HEX32(CR2_REQUESTS, cr2_at_arm & CR2_REQUESTS);
    TEST_ASSERT_TRUE(dma_is_running(&stream));                  // and the stream was started before that
}

void test_start_clears_a_stale_end_of_conversion_and_overrun_before_the_stream_starts(void) {
    set_mic_sequence();
    regs.SR = SR_EOC | SR_OVR;

    TEST_ASSERT_EQUAL(ADC_DMA_OK, adc_dma_start(&pair, buffer, BUFFER_ITEMS).status);

    TEST_ASSERT_EQUAL_HEX32(SR_BOTH_CLEARED, sr_at_start[0]);
}

void test_start_accepts_a_buffer_that_is_a_whole_number_of_frames(void) {
    const uint8_t two[] = {4u, 1u};
    const uint8_t four[] = {4u, 1u, 4u, 1u};

    set_sequence(two, 2u);
    TEST_ASSERT_EQUAL(ADC_DMA_OK, adc_dma_start(&pair, buffer, 64u).status);
    TEST_ASSERT_EQUAL_UINT32(0u, adc_dma_stop(&pair).status);

    set_sequence(four, 4u);
    TEST_ASSERT_EQUAL(ADC_DMA_OK, adc_dma_start(&pair, buffer, 64u).status);
}

void test_start_refuses_a_buffer_that_cuts_a_frame_and_starts_nothing(void) {
    const uint8_t three[] = {4u, 1u, 17u};
    set_sequence(three, 3u);

    const Adc_Dma_Result_t result = adc_dma_start(&pair, buffer, 64u);        // 64 = 21 frames and 1 over

    TEST_ASSERT_EQUAL(ADC_DMA_ERR_SEQUENCE, result.status);
    TEST_ASSERT_EQUAL_UINT32(64u, result.code);
    TEST_ASSERT_EQUAL_UINT32(0u, start_calls);
    TEST_ASSERT_EQUAL_HEX32(0u, regs.CR2);
    TEST_ASSERT_FALSE(dma_is_running(&stream));
}

void test_start_refuses_no_items_and_starts_nothing(void) {
    set_mic_sequence();

    const Adc_Dma_Result_t result = adc_dma_start(&pair, buffer, 0u);

    TEST_ASSERT_EQUAL(ADC_DMA_ERR_SEQUENCE, result.status);
    TEST_ASSERT_EQUAL_UINT32(0u, result.code);
    TEST_ASSERT_EQUAL_UINT32(0u, start_calls);
}

void test_start_without_a_sequence_is_refused_with_a_length_of_zero(void) {
    const Adc_Dma_Result_t result = adc_dma_start(&pair, buffer, BUFFER_ITEMS);

    TEST_ASSERT_EQUAL(ADC_DMA_ERR_SEQUENCE, result.status);
    TEST_ASSERT_EQUAL_UINT32(0u, result.code);
    TEST_ASSERT_EQUAL_UINT32(0u, start_calls);
    TEST_ASSERT_EQUAL_HEX32(0u, regs.CR2);
}

void test_start_while_the_stream_runs_is_busy_and_touches_nothing(void) {
    start_scan();
    const uint32_t cr2_before = regs.CR2;
    regs.SR = SR_OVR;

    const Adc_Dma_Result_t result = adc_dma_start(&pair, buffer, BUFFER_ITEMS);

    TEST_ASSERT_EQUAL(ADC_DMA_ERR_BUSY, result.status);
    TEST_ASSERT_EQUAL_UINT32(1u, start_calls);
    TEST_ASSERT_EQUAL_HEX32(cr2_before, regs.CR2);
    TEST_ASSERT_EQUAL_HEX32(SR_OVR, regs.SR);           // the flags were not cleared either
}

void test_start_when_the_dma_refuses_carries_its_status_and_arms_nothing(void) {
    set_mic_sequence();
    TEST_ASSERT_EQUAL(ADC_OK, adc_scan_config(&adc, ADC_TRIGGER_TIM8_TRGO).status);
    start_refusal = (Dma_Result_t){.status = DMA_ERR_ALIGN};

    const Adc_Dma_Result_t result = adc_dma_start(&pair, buffer, BUFFER_ITEMS);

    TEST_ASSERT_EQUAL(ADC_DMA_ERR_DMA, result.status);
    TEST_ASSERT_EQUAL_UINT32(DMA_ERR_ALIGN, result.code);
    TEST_ASSERT_EQUAL_HEX32(0u, regs.CR2 & (CR2_REQUESTS | CR2_EXTEN_MASK));
}

void test_start_with_null_fails_with_null(void) {
    set_mic_sequence();
    Adc_Dma_t broken = {.adc = nullptr, .stream = &stream};

    TEST_ASSERT_EQUAL(ADC_DMA_ERR_NULL, adc_dma_start(nullptr, buffer, BUFFER_ITEMS).status);
    TEST_ASSERT_EQUAL(ADC_DMA_ERR_NULL, adc_dma_start(&pair, nullptr, BUFFER_ITEMS).status);
    TEST_ASSERT_EQUAL(ADC_DMA_ERR_NULL, adc_dma_start(&broken, buffer, BUFFER_ITEMS).status);
    TEST_ASSERT_EQUAL_UINT32(0u, start_calls);
}

/* ---- adc_dma_stop ----------------------------------------------------- */

void test_stop_turns_the_trigger_off_first_then_stops_the_stream_then_turns_the_requests_off(void) {
    start_scan();

    const Adc_Dma_Result_t result = adc_dma_stop(&pair);

    TEST_ASSERT_EQUAL(ADC_DMA_OK, result.status);
    TEST_ASSERT_EQUAL(ADC_DMA_OP_STOP, result.operation);
    TEST_ASSERT_EQUAL_UINT32(1u, wait_calls);
    TEST_ASSERT_EQUAL_HEX32(0u, cr2_at_wait & CR2_EXTEN_MASK);          // no new conversion
    TEST_ASSERT_EQUAL_HEX32(CR2_REQUESTS, cr2_at_wait & CR2_REQUESTS);  // still asking while it stops
    TEST_ASSERT_EQUAL_HEX32(0u, regs.CR2 & CR2_REQUESTS);               // and quiet afterwards
    TEST_ASSERT_FALSE(dma_is_running(&stream));
}

void test_stop_keeps_the_trigger_choice_so_a_restart_works(void) {
    start_scan();

    TEST_ASSERT_EQUAL(ADC_DMA_OK, adc_dma_stop(&pair).status);

    TEST_ASSERT_EQUAL_HEX32(0x0E000000u, regs.CR2 & 0x0F000000u);        // EXTSEL still TIM8 TRGO
}

void test_stop_when_the_stream_does_not_stop_leaves_the_requests_on_and_the_trigger_off(void) {
    start_scan();
    wait_result = false;

    const Adc_Dma_Result_t result = adc_dma_stop(&pair);

    TEST_ASSERT_EQUAL(ADC_DMA_ERR_DMA, result.status);
    TEST_ASSERT_EQUAL(ADC_DMA_OP_STOP, result.operation);
    TEST_ASSERT_EQUAL_UINT32(DMA_ERR_TIMEOUT, result.code);
    TEST_ASSERT_EQUAL_HEX32(CR2_REQUESTS, regs.CR2 & CR2_REQUESTS);
    TEST_ASSERT_EQUAL_HEX32(0u, regs.CR2 & CR2_EXTEN_MASK);
}

void test_stop_with_nothing_running_is_fine_and_leaves_the_requests_off(void) {
    TEST_ASSERT_EQUAL(ADC_DMA_OK, adc_dma_stop(&pair).status);

    TEST_ASSERT_EQUAL_UINT32(0u, wait_calls);
    TEST_ASSERT_EQUAL_HEX32(0u, regs.CR2 & (CR2_REQUESTS | CR2_EXTEN_MASK));
}

void test_stop_with_null_fails_with_null(void) {
    Adc_Dma_t broken = {.adc = nullptr, .stream = &stream};

    TEST_ASSERT_EQUAL(ADC_DMA_ERR_NULL, adc_dma_stop(nullptr).status);
    TEST_ASSERT_EQUAL(ADC_DMA_ERR_NULL, adc_dma_stop(&broken).status);
}

/* ---- adc_dma_overrun_seen --------------------------------------------- */

void test_overrun_seen_is_false_with_no_flag(void) {
    TEST_ASSERT_FALSE(adc_dma_overrun_seen(&pair));
}

void test_overrun_seen_ignores_the_end_of_conversion_flag(void) {
    regs.SR = SR_EOC;

    TEST_ASSERT_FALSE(adc_dma_overrun_seen(&pair));
}

void test_overrun_seen_is_true_with_the_overrun_flag_and_does_not_clear_it(void) {
    regs.SR = SR_OVR | SR_EOC;

    TEST_ASSERT_TRUE(adc_dma_overrun_seen(&pair));
    TEST_ASSERT_TRUE(adc_dma_overrun_seen(&pair));
    TEST_ASSERT_EQUAL_HEX32(SR_OVR | SR_EOC, regs.SR);
}

void test_overrun_seen_with_null_is_false(void) {
    Adc_Dma_t broken = {.adc = nullptr, .stream = &stream};

    TEST_ASSERT_FALSE(adc_dma_overrun_seen(nullptr));
    TEST_ASSERT_FALSE(adc_dma_overrun_seen(&broken));
}

/* ---- adc_dma_recover -------------------------------------------------- */

void test_recover_restarts_the_scan_with_the_buffer_of_the_last_start(void) {
    start_scan();
    regs.SR = SR_OVR;

    const Adc_Dma_Result_t result = adc_dma_recover(&pair);

    TEST_ASSERT_EQUAL(ADC_DMA_OK, result.status);
    TEST_ASSERT_EQUAL(ADC_DMA_OP_RECOVER, result.operation);
    TEST_ASSERT_EQUAL_UINT32(2u, start_calls);
    TEST_ASSERT_EQUAL_PTR(buffer, start_memory[1]);
    TEST_ASSERT_EQUAL_UINT16(BUFFER_ITEMS, start_count[1]);
    TEST_ASSERT_EQUAL_UINT((uintptr_t)&regs.DR, start_peripheral[1]);
    TEST_ASSERT_TRUE(dma_is_running(&stream));
}

void test_recover_turns_the_requests_off_and_on_with_the_overrun_cleared_between(void) {
    start_scan();
    regs.SR = SR_OVR;

    TEST_ASSERT_EQUAL(ADC_DMA_OK, adc_dma_recover(&pair).status);

    TEST_ASSERT_EQUAL_HEX32(0u, cr2_at_start[1] & CR2_REQUESTS);         // off when the stream restarts
    TEST_ASSERT_EQUAL_HEX32(0u, cr2_at_start[1] & CR2_EXTEN_MASK);       // and no trigger yet
    TEST_ASSERT_EQUAL_HEX32(SR_BOTH_CLEARED, sr_at_start[1]);            // the overrun cleared
    TEST_ASSERT_EQUAL_HEX32(CR2_REQUESTS, regs.CR2 & CR2_REQUESTS);      // on again
    TEST_ASSERT_EQUAL_HEX32(CR2_EXTEN_RISE, regs.CR2 & CR2_EXTEN_MASK);  // and armed
}

void test_recover_stops_the_stream_while_the_trigger_is_off(void) {
    start_scan();

    TEST_ASSERT_EQUAL(ADC_DMA_OK, adc_dma_recover(&pair).status);

    TEST_ASSERT_EQUAL_UINT32(1u, wait_calls);
    TEST_ASSERT_EQUAL_HEX32(0u, cr2_at_wait & CR2_EXTEN_MASK);
}

void test_recover_before_any_start_is_refused(void) {
    const Adc_Dma_Result_t result = adc_dma_recover(&pair);

    TEST_ASSERT_EQUAL(ADC_DMA_ERR_NOT_STARTED, result.status);
    TEST_ASSERT_EQUAL(ADC_DMA_OP_RECOVER, result.operation);
    TEST_ASSERT_EQUAL_UINT32(0u, start_calls);
    TEST_ASSERT_EQUAL_UINT32(0u, wait_calls);
}

void test_recover_when_the_stream_does_not_stop_reports_it_and_starts_nothing(void) {
    start_scan();
    wait_result = false;

    const Adc_Dma_Result_t result = adc_dma_recover(&pair);

    TEST_ASSERT_EQUAL(ADC_DMA_ERR_DMA, result.status);
    TEST_ASSERT_EQUAL(ADC_DMA_OP_RECOVER, result.operation);
    TEST_ASSERT_EQUAL_UINT32(DMA_ERR_TIMEOUT, result.code);
    TEST_ASSERT_EQUAL_UINT32(1u, start_calls);
}

void test_recover_when_the_restart_is_refused_reports_it_with_the_requests_off(void) {
    start_scan();
    start_refusal = (Dma_Result_t){.status = DMA_ERR_COUNT};
    refuse_from_call = 1u;

    const Adc_Dma_Result_t result = adc_dma_recover(&pair);

    TEST_ASSERT_EQUAL(ADC_DMA_ERR_DMA, result.status);
    TEST_ASSERT_EQUAL(ADC_DMA_OP_RECOVER, result.operation);
    TEST_ASSERT_EQUAL_UINT32(DMA_ERR_COUNT, result.code);
    TEST_ASSERT_EQUAL_HEX32(0u, regs.CR2 & (CR2_REQUESTS | CR2_EXTEN_MASK));
}

void test_recover_twice_works_the_same_each_time(void) {
    start_scan();

    TEST_ASSERT_EQUAL(ADC_DMA_OK, adc_dma_recover(&pair).status);
    TEST_ASSERT_EQUAL(ADC_DMA_OK, adc_dma_recover(&pair).status);

    TEST_ASSERT_TRUE(dma_is_running(&stream));
    TEST_ASSERT_EQUAL_HEX32(CR2_REQUESTS, regs.CR2 & CR2_REQUESTS);
}

void test_recover_with_null_fails_with_null(void) {
    Adc_Dma_t broken = {.adc = nullptr, .stream = &stream};

    TEST_ASSERT_EQUAL(ADC_DMA_ERR_NULL, adc_dma_recover(nullptr).status);
    TEST_ASSERT_EQUAL(ADC_DMA_ERR_NULL, adc_dma_recover(&broken).status);
}

static void run_init_tests(void) {
    RUN_TEST(test_init_pairs_the_adc_with_the_stream);
    RUN_TEST(test_init_starts_nothing_and_touches_no_register);
    RUN_TEST(test_init_refuses_a_stream_that_does_not_write_memory);
    RUN_TEST(test_init_refuses_a_stream_that_does_not_wrap_around);
    RUN_TEST(test_init_refuses_items_that_are_not_16_bit);
    RUN_TEST(test_init_reports_everything_wrong_with_the_stream_at_once);
    RUN_TEST(test_init_that_fails_leaves_the_output_alone);
    RUN_TEST(test_init_with_null_fails_with_null);
}

static void run_start_tests(void) {
    RUN_TEST(test_start_gives_the_stream_the_data_register_the_buffer_and_the_count);
    RUN_TEST(test_start_turns_on_the_requests_and_arms_the_trigger);
    RUN_TEST(test_start_with_the_software_trigger_turns_on_the_requests_and_arms_nothing);
    RUN_TEST(test_start_starts_the_stream_before_the_requests_and_the_trigger);
    RUN_TEST(test_start_arms_the_trigger_last_when_the_requests_are_already_up);
    RUN_TEST(test_start_clears_a_stale_end_of_conversion_and_overrun_before_the_stream_starts);
    RUN_TEST(test_start_accepts_a_buffer_that_is_a_whole_number_of_frames);
    RUN_TEST(test_start_refuses_a_buffer_that_cuts_a_frame_and_starts_nothing);
    RUN_TEST(test_start_refuses_no_items_and_starts_nothing);
    RUN_TEST(test_start_without_a_sequence_is_refused_with_a_length_of_zero);
    RUN_TEST(test_start_while_the_stream_runs_is_busy_and_touches_nothing);
    RUN_TEST(test_start_when_the_dma_refuses_carries_its_status_and_arms_nothing);
    RUN_TEST(test_start_with_null_fails_with_null);
}

static void run_stop_overrun_recover_tests(void) {
    RUN_TEST(test_stop_turns_the_trigger_off_first_then_stops_the_stream_then_turns_the_requests_off);
    RUN_TEST(test_stop_keeps_the_trigger_choice_so_a_restart_works);
    RUN_TEST(test_stop_when_the_stream_does_not_stop_leaves_the_requests_on_and_the_trigger_off);
    RUN_TEST(test_stop_with_nothing_running_is_fine_and_leaves_the_requests_off);
    RUN_TEST(test_stop_with_null_fails_with_null);
    RUN_TEST(test_overrun_seen_is_false_with_no_flag);
    RUN_TEST(test_overrun_seen_ignores_the_end_of_conversion_flag);
    RUN_TEST(test_overrun_seen_is_true_with_the_overrun_flag_and_does_not_clear_it);
    RUN_TEST(test_overrun_seen_with_null_is_false);
    RUN_TEST(test_recover_restarts_the_scan_with_the_buffer_of_the_last_start);
    RUN_TEST(test_recover_turns_the_requests_off_and_on_with_the_overrun_cleared_between);
    RUN_TEST(test_recover_stops_the_stream_while_the_trigger_is_off);
    RUN_TEST(test_recover_before_any_start_is_refused);
    RUN_TEST(test_recover_when_the_stream_does_not_stop_reports_it_and_starts_nothing);
    RUN_TEST(test_recover_when_the_restart_is_refused_reports_it_with_the_requests_off);
    RUN_TEST(test_recover_twice_works_the_same_each_time);
    RUN_TEST(test_recover_with_null_fails_with_null);
}

int main(void) {
    UNITY_BEGIN();

    run_init_tests();
    run_start_tests();
    run_stop_overrun_recover_tests();

    return UNITY_END();
}
