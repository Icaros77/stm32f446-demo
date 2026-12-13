//
// Tests for the dma driver: one stream of a DMA controller.
//
// The "hardware" is a fake DMA_TypeDef (the controller: status and clear registers) and a fake
// DMA_Stream_TypeDef (CR, NDTR, PAR, M0AR, FCR). dma_stop waits for EN to read 0, which a fake
// register cannot do by itself, so common_wait_for is replaced (--wrap) by a scripted fake that
// says what the wait ended with and records what it was asked to wait for.
//
// Every expected value is worked out by hand from the reference manual (RM0390), not taken from
// the driver:
//   CR:  EN 0x1, DMEIE 0x2, TEIE 0x4, HTIE 0x8, TCIE 0x10, DIR memory-to-peripheral 0x40,
//        CIRC 0x100, MINC 0x400, PL at bit 16, CHSEL at bit 25
//        PSIZE at bit 11 and MSIZE at bit 13, two bits each: 0 is 8 bit, 1 is 16 bit, 2 is 32 bit,
//        so a 16-bit item sets 0x800 | 0x2000 = 0x2800 and a 32-bit item 0x1000 | 0x4000 = 0x5000
//   The five flags of a stream, relative to where its group starts:
//        FEIF 0x01, DMEIF 0x04, TEIF 0x08, HTIF 0x10, TCIF 0x20 (bits 1, 6 and 7 are reserved)
//   Where the groups start: stream 0 or 4 at bit 0, 1 or 5 at bit 6, 2 or 6 at bit 16,
//        3 or 7 at bit 22; streams 0..3 are in LISR / LIFCR, streams 4..7 in HISR / HIFCR

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "dma.h"

#define SENTINEL 0xDEADBEEFu

static DMA_TypeDef controller;
static DMA_Stream_TypeDef stream;
static Dma_t dma;

// ---- the scripted wait ----

static bool wait_result;
static uint32_t wait_calls;
static const volatile uint32_t *wait_reg;
static uint32_t wait_mask;
static uint32_t wait_value;
static uint32_t wait_countdown;
static uint32_t cr_when_waited;

bool __wrap_common_wait_for(
    const volatile uint32_t *reg, const uint32_t mask, const uint32_t value, const uint32_t countdown
) {
    wait_calls++;
    wait_reg = reg;
    wait_mask = mask;
    wait_value = value;
    wait_countdown = countdown;
    cr_when_waited = stream.CR;
    return wait_result;
}

void setUp(void) {
    memset(&controller, 0, sizeof controller);
    memset(&stream, 0, sizeof stream);
    memset(&dma, 0, sizeof dma);
    wait_result = true;
    wait_calls = 0u;
    wait_reg = nullptr;
    wait_mask = 0u;
    wait_value = 0u;
    wait_countdown = 0u;
    cr_when_waited = 0u;
}

void tearDown(void) {}

// ---- helpers ----

static Dma_Config rx_config(void) {
    return (Dma_Config){
        .channel = 4u,
        .direction = DMA_DIR_PERIPHERAL_TO_MEMORY,
        .circular = true,
        .priority = DMA_PRIORITY_HIGH,
        .irq = DMA_IRQ_TRANSFER_COMPLETE | DMA_IRQ_HALF_TRANSFER,
    };
}

static Dma_Config tx_config(void) {
    return (Dma_Config){
        .channel = 4u,
        .direction = DMA_DIR_MEMORY_TO_PERIPHERAL,
        .circular = false,
        .priority = DMA_PRIORITY_MEDIUM,
        .irq = DMA_IRQ_TRANSFER_COMPLETE,
    };
}

// channel 4, peripheral to memory, circular, high priority, TC and HT interrupts
#define RX_CR 0x08020518u
// channel 4, memory to peripheral, normal, medium priority, TC interrupt
#define TX_CR 0x08010450u

static void init_ok(const uint8_t index, const Dma_Config config) {
    const Dma_Result_t result = dma_init(&dma, &controller, &stream, index, &config);
    TEST_ASSERT_EQUAL(DMA_OK, result.status);
}

// the address of USART2's data register: USART2 at 0x40004400, DR at offset 4
#define USART2_DR 0x40004404u

// ADC1 at 0x40012000, DR at offset 0x4C
#define ADC1_DR 0x4001204Cu

/* ---- dma_init ---- */

void test_init_writes_the_control_register_of_a_receive_stream(void) {
    init_ok(5u, rx_config());

    TEST_ASSERT_EQUAL_HEX32(RX_CR, stream.CR);
}

void test_init_writes_the_control_register_of_a_transmit_stream(void) {
    init_ok(6u, tx_config());

    TEST_ASSERT_EQUAL_HEX32(TX_CR, stream.CR);
}

void test_init_encodes_the_highest_channel_the_highest_priority_and_all_interrupts(void) {
    const Dma_Config config = {
        .channel = 7u,
        .direction = DMA_DIR_PERIPHERAL_TO_MEMORY,
        .circular = false,
        .priority = DMA_PRIORITY_VERY_HIGH,
        .irq = DMA_IRQ_DIRECT_MODE_ERROR | DMA_IRQ_TRANSFER_ERROR
             | DMA_IRQ_HALF_TRANSFER | DMA_IRQ_TRANSFER_COMPLETE,
    };

    init_ok(0u, config);

    TEST_ASSERT_EQUAL_HEX32(0x0E03041Eu, stream.CR);
}

void test_init_replaces_what_the_control_register_held_before(void) {
    stream.CR = 0x0000A6A0u;                // some leftovers, EN clear

    init_ok(5u, rx_config());

    TEST_ASSERT_EQUAL_HEX32(RX_CR, stream.CR);
}

void test_init_does_not_start_the_stream_and_leaves_its_addresses_alone(void) {
    stream.PAR = 0x11111111u;
    stream.M0AR = 0x22222222u;
    stream.NDTR = 0x3333u;
    stream.FCR = 0x00000021u;

    init_ok(5u, rx_config());

    TEST_ASSERT_BITS(0x1u, 0u, stream.CR);          // EN
    TEST_ASSERT_EQUAL_HEX32(0x11111111u, stream.PAR);
    TEST_ASSERT_EQUAL_HEX32(0x22222222u, stream.M0AR);
    TEST_ASSERT_EQUAL_HEX32(0x3333u, stream.NDTR);
    TEST_ASSERT_EQUAL_HEX32(0x00000021u, stream.FCR);
}

void test_init_fills_the_handle(void) {
    init_ok(5u, rx_config());

    TEST_ASSERT_EQUAL_PTR(&controller, dma.controller);
    TEST_ASSERT_EQUAL_PTR(&stream, dma.stream);
    TEST_ASSERT_EQUAL_UINT8(5u, dma.index);
}

void test_init_keeps_a_copy_of_the_config_in_the_handle(void) {
    const Dma_Config config = tx_config();

    TEST_ASSERT_EQUAL(DMA_OK, dma_init(&dma, &controller, &stream, 6u, &config).status);

    TEST_ASSERT_EQUAL_UINT8(4u, dma.config.channel);
    TEST_ASSERT_EQUAL(DMA_DIR_MEMORY_TO_PERIPHERAL, dma.config.direction);
    TEST_ASSERT_FALSE(dma.config.circular);
    TEST_ASSERT_EQUAL(DMA_PRIORITY_MEDIUM, dma.config.priority);
    TEST_ASSERT_EQUAL_HEX32(DMA_IRQ_TRANSFER_COMPLETE, dma.config.irq);
}

void test_init_with_16_bit_items_sets_both_size_fields(void) {
    // the shape of an ADC scan: channel 0, peripheral to memory, circular, high priority, HT and TC
    const Dma_Config config = {
        .channel = 0u,
        .direction = DMA_DIR_PERIPHERAL_TO_MEMORY,
        .circular = true,
        .priority = DMA_PRIORITY_HIGH,
        .irq = DMA_IRQ_HALF_TRANSFER | DMA_IRQ_TRANSFER_COMPLETE,
        .data_size = DMA_SIZE_16BIT,
    };

    init_ok(0u, config);

    TEST_ASSERT_EQUAL_HEX32(0x00022D18u, stream.CR);
}

void test_init_with_32_bit_items_sets_both_size_fields(void) {
    Dma_Config config = rx_config();
    config.data_size = DMA_SIZE_32BIT;

    init_ok(5u, config);

    TEST_ASSERT_EQUAL_HEX32(RX_CR | 0x5000u, stream.CR);
}

void test_init_with_8_bit_items_written_out_is_the_same_as_leaving_it_out(void) {
    Dma_Config config = rx_config();
    config.data_size = DMA_SIZE_8BIT;

    init_ok(5u, config);

    TEST_ASSERT_EQUAL_HEX32(RX_CR, stream.CR);
}

void test_init_with_an_item_size_that_does_not_exist_is_a_config_error_and_writes_nothing(void) {
    Dma_Config config = rx_config();
    config.data_size = (DMA_SIZE)3u;                // the reserved value of PSIZE and MSIZE
    stream.CR = 0x00000400u;
    Dma_t handle;
    memset(&handle, 0x5A, sizeof handle);

    const Dma_Result_t result = dma_init(&handle, &controller, &stream, 5u, &config);

    TEST_ASSERT_EQUAL(DMA_ERR_CONFIG, result.status);
    TEST_ASSERT_EQUAL_HEX32(0x00000400u, stream.CR);
    TEST_ASSERT_EACH_EQUAL_UINT8(0x5A, &handle, sizeof handle);
}

void test_init_keeps_the_item_size_in_the_handle(void) {
    Dma_Config config = rx_config();
    config.data_size = DMA_SIZE_16BIT;

    init_ok(5u, config);

    TEST_ASSERT_EQUAL(DMA_SIZE_16BIT, dma.config.data_size);
}

void test_init_accepts_every_stream_index(void) {
    for (uint8_t index = 0u; index < 8u; index++) {
        Dma_t handle;
        const Dma_Config config = rx_config();

        const Dma_Result_t result = dma_init(&handle, &controller, &stream, index, &config);

        TEST_ASSERT_EQUAL(DMA_OK, result.status);
        TEST_ASSERT_EQUAL_UINT8(index, handle.index);
    }
}

void test_init_ok_result_has_no_detail(void) {
    const Dma_Config config = rx_config();

    const Dma_Result_t result = dma_init(&dma, &controller, &stream, 5u, &config);

    TEST_ASSERT_EQUAL(DMA_OP_INIT, result.operation);
    TEST_ASSERT_EQUAL_UINT32(0u, result.code);
    TEST_ASSERT_EQUAL_UINT32(0u, result.line);
}

void test_init_with_a_null_argument_touches_nothing(void) {
    const Dma_Config config = rx_config();
    stream.CR = 0x00000400u;
    Dma_t handle;
    memset(&handle, 0x5A, sizeof handle);

    TEST_ASSERT_EQUAL(DMA_ERR_NULL, dma_init(nullptr, &controller, &stream, 5u, &config).status);
    TEST_ASSERT_EQUAL(DMA_ERR_NULL, dma_init(&handle, nullptr, &stream, 5u, &config).status);
    TEST_ASSERT_EQUAL(DMA_ERR_NULL, dma_init(&handle, &controller, nullptr, 5u, &config).status);
    TEST_ASSERT_EQUAL(DMA_ERR_NULL, dma_init(&handle, &controller, &stream, 5u, nullptr).status);

    TEST_ASSERT_EQUAL_HEX32(0x00000400u, stream.CR);
    TEST_ASSERT_EACH_EQUAL_UINT8(0x5A, &handle, sizeof handle);
}

void test_init_out_of_range_values_are_config_errors(void) {
    Dma_Config config = rx_config();

    TEST_ASSERT_EQUAL(DMA_ERR_CONFIG, dma_init(&dma, &controller, &stream, 8u, &config).status);

    config = rx_config();
    config.channel = 8u;
    TEST_ASSERT_EQUAL(DMA_ERR_CONFIG, dma_init(&dma, &controller, &stream, 5u, &config).status);

    config = rx_config();
    config.direction = (DMA_DIR)2u;                 // memory to memory exists in the chip, not here
    TEST_ASSERT_EQUAL(DMA_ERR_CONFIG, dma_init(&dma, &controller, &stream, 5u, &config).status);

    config = rx_config();
    config.priority = (DMA_PRIORITY)4u;
    TEST_ASSERT_EQUAL(DMA_ERR_CONFIG, dma_init(&dma, &controller, &stream, 5u, &config).status);
}

void test_init_an_irq_bit_that_is_not_an_interrupt_enable_is_a_config_error(void) {
    Dma_Config config = rx_config();

    config.irq = 0x1u;                              // that bit is EN: it would start the stream
    TEST_ASSERT_EQUAL(DMA_ERR_CONFIG, dma_init(&dma, &controller, &stream, 5u, &config).status);

    config.irq = 0x20u;                             // PFCTRL
    TEST_ASSERT_EQUAL(DMA_ERR_CONFIG, dma_init(&dma, &controller, &stream, 5u, &config).status);

    config.irq = 0x00000400u;                       // MINC
    TEST_ASSERT_EQUAL(DMA_ERR_CONFIG, dma_init(&dma, &controller, &stream, 5u, &config).status);
}

void test_init_config_error_leaves_the_register_and_the_handle_alone(void) {
    Dma_Config config = rx_config();
    config.channel = 9u;
    stream.CR = 0x00000400u;
    Dma_t handle;
    memset(&handle, 0x5A, sizeof handle);

    const Dma_Result_t result = dma_init(&handle, &controller, &stream, 5u, &config);

    TEST_ASSERT_EQUAL(DMA_ERR_CONFIG, result.status);
    TEST_ASSERT_EQUAL(DMA_OP_INIT, result.operation);
    TEST_ASSERT_NOT_EQUAL_UINT32(0u, result.line);
    TEST_ASSERT_EQUAL_HEX32(0x00000400u, stream.CR);
    TEST_ASSERT_EACH_EQUAL_UINT8(0x5A, &handle, sizeof handle);
}

void test_init_of_a_running_stream_is_busy_and_changes_nothing(void) {
    const Dma_Config config = rx_config();
    stream.CR = 0x00000401u;                        // EN and MINC
    Dma_t handle;
    memset(&handle, 0x5A, sizeof handle);

    const Dma_Result_t result = dma_init(&handle, &controller, &stream, 5u, &config);

    TEST_ASSERT_EQUAL(DMA_ERR_BUSY, result.status);
    TEST_ASSERT_EQUAL(DMA_OP_INIT, result.operation);
    TEST_ASSERT_EQUAL_HEX32(0x00000401u, result.code);          // the CR it found
    TEST_ASSERT_NOT_EQUAL_UINT32(0u, result.line);
    TEST_ASSERT_EQUAL_HEX32(0x00000401u, stream.CR);
    TEST_ASSERT_EACH_EQUAL_UINT8(0x5A, &handle, sizeof handle);
}

/* ---- dma_start ---- */

void test_start_loads_the_addresses_and_the_count_and_sets_en(void) {
    static uint8_t buffer[256];
    init_ok(5u, rx_config());

    const Dma_Result_t result = dma_start(&dma, USART2_DR, buffer, sizeof buffer);

    TEST_ASSERT_EQUAL(DMA_OK, result.status);
    TEST_ASSERT_EQUAL(DMA_OP_START, result.operation);
    TEST_ASSERT_EQUAL_HEX32(USART2_DR, stream.PAR);
    TEST_ASSERT_EQUAL_HEX32((uint32_t)(uintptr_t)buffer, stream.M0AR);   // as much of it as the chip has
    TEST_ASSERT_EQUAL_UINT32(256u, stream.NDTR);
    TEST_ASSERT_BITS(0x1u, 0x1u, stream.CR);
}

void test_start_keeps_the_configuration_of_the_control_register(void) {
    static uint8_t buffer[16];
    init_ok(6u, tx_config());

    TEST_ASSERT_EQUAL(DMA_OK, dma_start(&dma, USART2_DR, buffer, sizeof buffer).status);

    TEST_ASSERT_EQUAL_HEX32(TX_CR | 0x1u, stream.CR);
}

void test_start_counts_items_and_not_bytes(void) {
    static uint16_t samples[100];
    Dma_Config config = rx_config();
    config.data_size = DMA_SIZE_16BIT;
    init_ok(5u, config);

    TEST_ASSERT_EQUAL(DMA_OK, dma_start(&dma, ADC1_DR, samples, 100u).status);

    TEST_ASSERT_EQUAL_UINT32(100u, stream.NDTR);                // not 200
    TEST_ASSERT_EQUAL_HEX32((uint32_t)(uintptr_t)samples, stream.M0AR);
    TEST_ASSERT_EQUAL_HEX32(ADC1_DR, stream.PAR);
}

void test_start_with_16_bit_items_and_an_odd_memory_address_is_an_align_error_and_loads_nothing(void) {
    static uint16_t samples[8];
    Dma_Config config = rx_config();
    config.data_size = DMA_SIZE_16BIT;
    init_ok(5u, config);
    const uint32_t cr_before = stream.CR;
    uint8_t *odd = (uint8_t *)samples + 1;

    const Dma_Result_t result = dma_start(&dma, ADC1_DR, odd, 4u);

    TEST_ASSERT_EQUAL(DMA_ERR_ALIGN, result.status);
    TEST_ASSERT_EQUAL(DMA_OP_START, result.operation);
    TEST_ASSERT_EQUAL_UINT32((uint32_t)(uintptr_t)odd, result.code);
    TEST_ASSERT_NOT_EQUAL_UINT32(0u, result.line);
    TEST_ASSERT_EQUAL_HEX32(0u, stream.PAR);
    TEST_ASSERT_EQUAL_HEX32(0u, stream.M0AR);
    TEST_ASSERT_EQUAL_HEX32(0u, stream.NDTR);
    TEST_ASSERT_EQUAL_HEX32(cr_before, stream.CR);              // EN not set
    TEST_ASSERT_EQUAL_HEX32(0u, controller.HIFCR);              // and no flag cleared
}

void test_start_with_16_bit_items_and_an_odd_peripheral_address_is_an_align_error(void) {
    static uint16_t samples[8];
    Dma_Config config = rx_config();
    config.data_size = DMA_SIZE_16BIT;
    init_ok(5u, config);

    const Dma_Result_t result = dma_start(&dma, ADC1_DR + 1u, samples, 4u);

    TEST_ASSERT_EQUAL(DMA_ERR_ALIGN, result.status);
    TEST_ASSERT_EQUAL_UINT32(ADC1_DR + 1u, result.code);
    TEST_ASSERT_EQUAL_HEX32(0u, stream.NDTR);
    TEST_ASSERT_BITS(0x1u, 0x0u, stream.CR);
}

void test_start_with_32_bit_items_wants_both_addresses_on_4_bytes(void) {
    static uint32_t words[8];
    Dma_Config config = rx_config();
    config.data_size = DMA_SIZE_32BIT;
    init_ok(5u, config);

    TEST_ASSERT_EQUAL(DMA_ERR_ALIGN, dma_start(&dma, ADC1_DR, (uint8_t *)words + 2, 4u).status);   // half-word aligned
    TEST_ASSERT_EQUAL(DMA_ERR_ALIGN, dma_start(&dma, ADC1_DR + 2u, words, 4u).status);
    TEST_ASSERT_EQUAL(DMA_OK, dma_start(&dma, ADC1_DR, &words[1], 4u).status);
}

void test_start_with_8_bit_items_takes_any_address(void) {
    static uint8_t bytes[8];
    init_ok(5u, rx_config());

    TEST_ASSERT_EQUAL(DMA_OK, dma_start(&dma, USART2_DR + 1u, &bytes[1], 4u).status);
    TEST_ASSERT_EQUAL_UINT32(4u, stream.NDTR);
}

void test_start_with_16_bit_items_and_a_zero_count_is_still_a_count_error(void) {
    static uint16_t samples[8];
    Dma_Config config = rx_config();
    config.data_size = DMA_SIZE_16BIT;
    init_ok(5u, config);

    TEST_ASSERT_EQUAL(DMA_ERR_COUNT, dma_start(&dma, ADC1_DR, samples, 0u).status);
}

void test_start_takes_the_largest_count(void) {
    static uint8_t buffer[4];
    init_ok(5u, rx_config());

    TEST_ASSERT_EQUAL(DMA_OK, dma_start(&dma, USART2_DR, buffer, 65535u).status);

    TEST_ASSERT_EQUAL_UINT32(65535u, stream.NDTR);
}

void test_start_clears_all_five_flags_of_a_low_stream_and_only_those(void) {
    static uint8_t buffer[16];
    init_ok(2u, rx_config());                       // stream 2: group at bit 16 of LISR / LIFCR

    TEST_ASSERT_EQUAL(DMA_OK, dma_start(&dma, USART2_DR, buffer, sizeof buffer).status);

    TEST_ASSERT_EQUAL_HEX32(0x003D0000u, controller.LIFCR);     // 0x3D = FEIF DMEIF TEIF HTIF TCIF
    TEST_ASSERT_EQUAL_HEX32(0u, controller.HIFCR);
}

void test_start_clears_the_flags_of_a_high_stream_through_hifcr(void) {
    static uint8_t buffer[16];
    init_ok(5u, rx_config());                       // stream 5: group at bit 6 of HISR / HIFCR

    TEST_ASSERT_EQUAL(DMA_OK, dma_start(&dma, USART2_DR, buffer, sizeof buffer).status);

    TEST_ASSERT_EQUAL_HEX32(0x00000F40u, controller.HIFCR);
    TEST_ASSERT_EQUAL_HEX32(0u, controller.LIFCR);
}

void test_start_of_a_running_stream_is_busy_and_loads_and_clears_nothing(void) {
    static uint8_t buffer[16];
    init_ok(5u, rx_config());
    TEST_ASSERT_EQUAL(DMA_OK, dma_start(&dma, USART2_DR, buffer, sizeof buffer).status);
    controller.HIFCR = SENTINEL;
    stream.PAR = 0x11111111u;
    stream.NDTR = 7u;

    const Dma_Result_t result = dma_start(&dma, 0x40004804u, buffer, 8u);

    TEST_ASSERT_EQUAL(DMA_ERR_BUSY, result.status);
    TEST_ASSERT_EQUAL(DMA_OP_START, result.operation);
    TEST_ASSERT_NOT_EQUAL_UINT32(0u, result.line);
    TEST_ASSERT_EQUAL_HEX32(0x11111111u, stream.PAR);
    TEST_ASSERT_EQUAL_UINT32(7u, stream.NDTR);
    TEST_ASSERT_EQUAL_HEX32(SENTINEL, controller.HIFCR);
}

void test_start_with_a_zero_count_is_a_count_error_and_loads_nothing(void) {
    static uint8_t buffer[16];
    init_ok(5u, rx_config());
    stream.PAR = 0x11111111u;

    const Dma_Result_t result = dma_start(&dma, USART2_DR, buffer, 0u);

    TEST_ASSERT_EQUAL(DMA_ERR_COUNT, result.status);
    TEST_ASSERT_EQUAL(DMA_OP_START, result.operation);
    TEST_ASSERT_EQUAL_HEX32(0x11111111u, stream.PAR);
    TEST_ASSERT_BITS(0x1u, 0u, stream.CR);
}

void test_start_with_a_null_argument_loads_nothing(void) {
    static uint8_t buffer[16];
    init_ok(5u, rx_config());
    stream.PAR = 0x11111111u;

    TEST_ASSERT_EQUAL(DMA_ERR_NULL, dma_start(nullptr, USART2_DR, buffer, 16u).status);
    TEST_ASSERT_EQUAL(DMA_ERR_NULL, dma_start(&dma, 0u, buffer, 16u).status);
    TEST_ASSERT_EQUAL(DMA_ERR_NULL, dma_start(&dma, USART2_DR, nullptr, 16u).status);

    Dma_t empty = {0};
    TEST_ASSERT_EQUAL(DMA_ERR_NULL, dma_start(&empty, USART2_DR, buffer, 16u).status);

    TEST_ASSERT_EQUAL_HEX32(0x11111111u, stream.PAR);
    TEST_ASSERT_BITS(0x1u, 0u, stream.CR);
}

/* ---- dma_stop ---- */

void test_stop_clears_en_and_waits_for_it_to_read_zero(void) {
    static uint8_t buffer[16];
    init_ok(5u, rx_config());
    TEST_ASSERT_EQUAL(DMA_OK, dma_start(&dma, USART2_DR, buffer, sizeof buffer).status);

    const Dma_Result_t result = dma_stop(&dma);

    TEST_ASSERT_EQUAL(DMA_OK, result.status);
    TEST_ASSERT_EQUAL(DMA_OP_STOP, result.operation);
    TEST_ASSERT_EQUAL_UINT32(1u, wait_calls);
    TEST_ASSERT_EQUAL_PTR(&stream.CR, wait_reg);
    TEST_ASSERT_EQUAL_HEX32(0x1u, wait_mask);                   // EN
    TEST_ASSERT_EQUAL_HEX32(0u, wait_value);                    // until it reads 0
    TEST_ASSERT_EQUAL_UINT32(1000000u, wait_countdown);
    TEST_ASSERT_BITS(0x1u, 0u, cr_when_waited);                 // EN was already cleared by then
}

void test_stop_keeps_the_rest_of_the_control_register(void) {
    static uint8_t buffer[16];
    init_ok(5u, rx_config());
    TEST_ASSERT_EQUAL(DMA_OK, dma_start(&dma, USART2_DR, buffer, sizeof buffer).status);

    TEST_ASSERT_EQUAL(DMA_OK, dma_stop(&dma).status);

    TEST_ASSERT_EQUAL_HEX32(RX_CR, stream.CR);
}

void test_stop_of_a_stopped_stream_answers_ok_without_waiting(void) {
    init_ok(5u, rx_config());

    const Dma_Result_t result = dma_stop(&dma);

    TEST_ASSERT_EQUAL(DMA_OK, result.status);
    TEST_ASSERT_EQUAL_UINT32(0u, wait_calls);
    TEST_ASSERT_EQUAL_HEX32(RX_CR, stream.CR);
}

void test_stop_that_never_completes_is_a_timeout_with_the_register_in_the_code(void) {
    static uint8_t buffer[16];
    init_ok(5u, rx_config());
    TEST_ASSERT_EQUAL(DMA_OK, dma_start(&dma, USART2_DR, buffer, sizeof buffer).status);
    wait_result = false;

    const Dma_Result_t result = dma_stop(&dma);

    TEST_ASSERT_EQUAL(DMA_ERR_TIMEOUT, result.status);
    TEST_ASSERT_EQUAL(DMA_OP_STOP, result.operation);
    TEST_ASSERT_EQUAL_HEX32(stream.CR, result.code);
    TEST_ASSERT_NOT_EQUAL_UINT32(0u, result.line);
}

void test_stop_with_a_null_handle_does_nothing(void) {
    Dma_t empty = {0};

    TEST_ASSERT_EQUAL(DMA_ERR_NULL, dma_stop(nullptr).status);
    TEST_ASSERT_EQUAL(DMA_ERR_NULL, dma_stop(&empty).status);
    TEST_ASSERT_EQUAL_UINT32(0u, wait_calls);
}

/* ---- dma_is_running ---- */

void test_is_running_follows_the_en_bit(void) {
    init_ok(5u, rx_config());
    TEST_ASSERT_FALSE(dma_is_running(&dma));

    stream.CR |= 0x1u;
    TEST_ASSERT_TRUE(dma_is_running(&dma));

    stream.CR &= ~0x1u;                     // the chip does this itself at the end of a normal transfer
    TEST_ASSERT_FALSE(dma_is_running(&dma));
}

void test_is_running_looks_at_en_and_nothing_else(void) {
    init_ok(5u, rx_config());
    stream.CR = 0xFFFFFFFEu;

    TEST_ASSERT_FALSE(dma_is_running(&dma));
}

void test_is_running_of_a_null_handle_is_false(void) {
    Dma_t empty = {0};

    TEST_ASSERT_FALSE(dma_is_running(nullptr));
    TEST_ASSERT_FALSE(dma_is_running(&empty));
}

/* ---- dma_remaining ---- */

void test_remaining_is_what_is_left_in_ndtr(void) {
    init_ok(5u, rx_config());
    stream.NDTR = 1234u;

    TEST_ASSERT_EQUAL_UINT16(1234u, dma_remaining(&dma));
}

void test_remaining_of_a_null_handle_is_zero(void) {
    Dma_t empty = {0};

    TEST_ASSERT_EQUAL_UINT16(0u, dma_remaining(nullptr));
    TEST_ASSERT_EQUAL_UINT16(0u, dma_remaining(&empty));
}

/* ---- dma_flags and dma_flags_clear ---- */

// For every stream: which status register its group is in, and its TCIF bit there.
//   stream 0: LISR bit 5, 1: bit 11, 2: bit 21, 3: bit 27, then the same in HISR for 4..7
static const struct {
    uint8_t index;
    bool high;
    uint32_t tcif;
} streams[] = {
    {0u, false, 0x00000020u}, {1u, false, 0x00000800u}, {2u, false, 0x00200000u}, {3u, false, 0x08000000u},
    {4u, true,  0x00000020u}, {5u, true,  0x00000800u}, {6u, true,  0x00200000u}, {7u, true,  0x08000000u},
};

static void init_stream(const uint8_t index) {
    const Dma_Config config = rx_config();
    TEST_ASSERT_EQUAL(DMA_OK, dma_init(&dma, &controller, &stream, index, &config).status);
}

void test_flags_report_the_transfer_complete_flag_of_every_stream(void) {
    for (size_t i = 0u; i < sizeof streams / sizeof streams[0]; i++) {
        memset(&controller, 0, sizeof controller);
        init_stream(streams[i].index);
        if (streams[i].high) { controller.HISR = streams[i].tcif; } else { controller.LISR = streams[i].tcif; }

        TEST_ASSERT_EQUAL_HEX32_MESSAGE(0x20u, dma_flags(&dma), "TCIF of this stream");
    }
}

void test_flags_ignore_the_other_register_and_the_neighbouring_streams(void) {
    for (size_t i = 0u; i < sizeof streams / sizeof streams[0]; i++) {
        memset(&controller, 0, sizeof controller);
        init_stream(streams[i].index);
        controller.LISR = 0xFFFFFFFFu;
        controller.HISR = 0xFFFFFFFFu;
        // clear the six bits of this stream's group, leave every other bit set
        const uint32_t group = streams[i].tcif | (streams[i].tcif >> 1) | (streams[i].tcif >> 2)
                             | (streams[i].tcif >> 3) | (streams[i].tcif >> 4) | (streams[i].tcif >> 5);
        if (streams[i].high) { controller.HISR &= ~group; } else { controller.LISR &= ~group; }

        TEST_ASSERT_EQUAL_HEX32_MESSAGE(0u, dma_flags(&dma), "no flag of this stream is set");
    }
}

void test_flags_map_each_flag_bit_to_its_own_flag(void) {
    init_stream(4u);                                // group at bit 0 of HISR

    controller.HISR = 0x01u;  TEST_ASSERT_EQUAL_HEX32(DMA_FLAG_FIFO_ERROR, dma_flags(&dma));
    controller.HISR = 0x04u;  TEST_ASSERT_EQUAL_HEX32(DMA_FLAG_DIRECT_MODE_ERROR, dma_flags(&dma));
    controller.HISR = 0x08u;  TEST_ASSERT_EQUAL_HEX32(DMA_FLAG_TRANSFER_ERROR, dma_flags(&dma));
    controller.HISR = 0x10u;  TEST_ASSERT_EQUAL_HEX32(DMA_FLAG_HALF_TRANSFER, dma_flags(&dma));
    controller.HISR = 0x20u;  TEST_ASSERT_EQUAL_HEX32(DMA_FLAG_TRANSFER_COMPLETE, dma_flags(&dma));
    controller.HISR = 0x3Du;  TEST_ASSERT_EQUAL_HEX32(0x3Du, dma_flags(&dma));
}

void test_flags_never_report_the_reserved_bits(void) {
    init_stream(0u);
    controller.LISR = 0x02u;                        // bit 1 of the group is reserved

    TEST_ASSERT_EQUAL_HEX32(0u, dma_flags(&dma));
}

void test_flags_of_a_null_handle_are_none(void) {
    Dma_t empty = {0};
    controller.LISR = 0xFFFFFFFFu;

    TEST_ASSERT_EQUAL_HEX32(0u, dma_flags(nullptr));
    TEST_ASSERT_EQUAL_HEX32(0u, dma_flags(&empty));
}

void test_flags_clear_writes_the_flag_of_every_stream_to_its_own_bit(void) {
    for (size_t i = 0u; i < sizeof streams / sizeof streams[0]; i++) {
        memset(&controller, 0, sizeof controller);
        init_stream(streams[i].index);

        dma_flags_clear(&dma, DMA_FLAG_TRANSFER_COMPLETE);

        TEST_ASSERT_EQUAL_HEX32_MESSAGE(streams[i].high ? 0u : streams[i].tcif, controller.LIFCR, "LIFCR");
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(streams[i].high ? streams[i].tcif : 0u, controller.HIFCR, "HIFCR");
    }
}

void test_flags_clear_writes_only_the_flags_that_were_asked_for(void) {
    init_stream(0u);

    dma_flags_clear(&dma, DMA_FLAG_TRANSFER_ERROR | DMA_FLAG_TRANSFER_COMPLETE);

    TEST_ASSERT_EQUAL_HEX32(0x28u, controller.LIFCR);
}

void test_flags_clear_of_a_high_stream_in_the_last_group(void) {
    init_stream(7u);                                // group at bit 22 of HIFCR

    dma_flags_clear(&dma, DMA_FLAG_HALF_TRANSFER);

    TEST_ASSERT_EQUAL_HEX32(0x04000000u, controller.HIFCR);
    TEST_ASSERT_EQUAL_HEX32(0u, controller.LIFCR);
}

void test_flags_clear_ignores_bits_that_are_not_flags(void) {
    init_stream(0u);
    controller.LIFCR = SENTINEL;
    controller.HIFCR = SENTINEL;

    dma_flags_clear(&dma, 0x02u | 0xFFFFFFC0u);     // the reserved bit, and bits above the group

    TEST_ASSERT_EQUAL_HEX32(SENTINEL, controller.LIFCR);
    TEST_ASSERT_EQUAL_HEX32(SENTINEL, controller.HIFCR);
}

void test_flags_clear_of_a_null_handle_does_nothing(void) {
    Dma_t empty = {0};
    controller.LIFCR = SENTINEL;
    controller.HIFCR = SENTINEL;

    dma_flags_clear(nullptr, DMA_FLAG_TRANSFER_COMPLETE);
    dma_flags_clear(&empty, DMA_FLAG_TRANSFER_COMPLETE);

    TEST_ASSERT_EQUAL_HEX32(SENTINEL, controller.LIFCR);
    TEST_ASSERT_EQUAL_HEX32(SENTINEL, controller.HIFCR);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_init_writes_the_control_register_of_a_receive_stream);
    RUN_TEST(test_init_writes_the_control_register_of_a_transmit_stream);
    RUN_TEST(test_init_encodes_the_highest_channel_the_highest_priority_and_all_interrupts);
    RUN_TEST(test_init_replaces_what_the_control_register_held_before);
    RUN_TEST(test_init_does_not_start_the_stream_and_leaves_its_addresses_alone);
    RUN_TEST(test_init_fills_the_handle);
    RUN_TEST(test_init_keeps_a_copy_of_the_config_in_the_handle);
    RUN_TEST(test_init_with_16_bit_items_sets_both_size_fields);
    RUN_TEST(test_init_with_32_bit_items_sets_both_size_fields);
    RUN_TEST(test_init_with_8_bit_items_written_out_is_the_same_as_leaving_it_out);
    RUN_TEST(test_init_with_an_item_size_that_does_not_exist_is_a_config_error_and_writes_nothing);
    RUN_TEST(test_init_keeps_the_item_size_in_the_handle);
    RUN_TEST(test_init_accepts_every_stream_index);
    RUN_TEST(test_init_ok_result_has_no_detail);
    RUN_TEST(test_init_with_a_null_argument_touches_nothing);
    RUN_TEST(test_init_out_of_range_values_are_config_errors);
    RUN_TEST(test_init_an_irq_bit_that_is_not_an_interrupt_enable_is_a_config_error);
    RUN_TEST(test_init_config_error_leaves_the_register_and_the_handle_alone);
    RUN_TEST(test_init_of_a_running_stream_is_busy_and_changes_nothing);
    RUN_TEST(test_start_loads_the_addresses_and_the_count_and_sets_en);
    RUN_TEST(test_start_keeps_the_configuration_of_the_control_register);
    RUN_TEST(test_start_counts_items_and_not_bytes);
    RUN_TEST(test_start_with_16_bit_items_and_an_odd_memory_address_is_an_align_error_and_loads_nothing);
    RUN_TEST(test_start_with_16_bit_items_and_an_odd_peripheral_address_is_an_align_error);
    RUN_TEST(test_start_with_32_bit_items_wants_both_addresses_on_4_bytes);
    RUN_TEST(test_start_with_8_bit_items_takes_any_address);
    RUN_TEST(test_start_with_16_bit_items_and_a_zero_count_is_still_a_count_error);
    RUN_TEST(test_start_takes_the_largest_count);
    RUN_TEST(test_start_clears_all_five_flags_of_a_low_stream_and_only_those);
    RUN_TEST(test_start_clears_the_flags_of_a_high_stream_through_hifcr);
    RUN_TEST(test_start_of_a_running_stream_is_busy_and_loads_and_clears_nothing);
    RUN_TEST(test_start_with_a_zero_count_is_a_count_error_and_loads_nothing);
    RUN_TEST(test_start_with_a_null_argument_loads_nothing);
    RUN_TEST(test_stop_clears_en_and_waits_for_it_to_read_zero);
    RUN_TEST(test_stop_keeps_the_rest_of_the_control_register);
    RUN_TEST(test_stop_of_a_stopped_stream_answers_ok_without_waiting);
    RUN_TEST(test_stop_that_never_completes_is_a_timeout_with_the_register_in_the_code);
    RUN_TEST(test_stop_with_a_null_handle_does_nothing);
    RUN_TEST(test_is_running_follows_the_en_bit);
    RUN_TEST(test_is_running_looks_at_en_and_nothing_else);
    RUN_TEST(test_is_running_of_a_null_handle_is_false);
    RUN_TEST(test_remaining_is_what_is_left_in_ndtr);
    RUN_TEST(test_remaining_of_a_null_handle_is_zero);
    RUN_TEST(test_flags_report_the_transfer_complete_flag_of_every_stream);
    RUN_TEST(test_flags_ignore_the_other_register_and_the_neighbouring_streams);
    RUN_TEST(test_flags_map_each_flag_bit_to_its_own_flag);
    RUN_TEST(test_flags_never_report_the_reserved_bits);
    RUN_TEST(test_flags_of_a_null_handle_are_none);
    RUN_TEST(test_flags_clear_writes_the_flag_of_every_stream_to_its_own_bit);
    RUN_TEST(test_flags_clear_writes_only_the_flags_that_were_asked_for);
    RUN_TEST(test_flags_clear_of_a_high_stream_in_the_last_group);
    RUN_TEST(test_flags_clear_ignores_bits_that_are_not_flags);
    RUN_TEST(test_flags_clear_of_a_null_handle_does_nothing);
    return UNITY_END();
}
