//
// Tests for uart_dma: a UART paired with the DMA streams that feed it.
//
// The real uart and dma drivers run here, on fake registers (one USART, one DMA controller and
// two streams), so what is checked is what the pair really does to the hardware. The order is
// the point of this module, and a fake register cannot say when it was written, so two calls
// are replaced (--wrap) by versions that note what CR3 held at that moment:
//   dma_start        the stream has to be started BEFORE the UART raises its request
//   common_wait_for  the stop of a stream waits for EN to read 0, and the UART's request has to
//                    still be up when it does: the request goes down only after the stream stopped
// What a fake register cannot show is a read: that the receiver is emptied before the stream
// starts (SR then DR) has no test here.
//
// Expected values are worked out from the reference manual (RM0390), not taken from the driver:
//   USART CR3: EIE bit 0 (0x01), DMAR bit 6 (0x40), DMAT bit 7 (0x80)
//   DMA stream CR: EN bit 0 (0x1)

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "uart_dma.h"

#define CR3_EIE   0x01u
#define CR3_DMAR  0x40u
#define CR3_DMAT  0x80u
#define CR3_RX    (CR3_DMAR | CR3_EIE)

#define RX_SIZE 64u

static USART_TypeDef usart;
static DMA_TypeDef controller;
static DMA_Stream_TypeDef rx_stream;
static DMA_Stream_TypeDef tx_stream;

static Uart_t uart;
static Dma_t rx_dma;
static Dma_t tx_dma;
static Uart_Dma_t pair;

static uint8_t buffer[RX_SIZE];
static const uint8_t message[] = {1, 2, 3, 4, 5};

// ---- what the wrapped calls saw ----

static uint32_t start_calls;
static uintptr_t start_peripheral;
static const uint8_t *start_memory;
static uint16_t start_count;
static uint32_t cr3_at_start;
static Dma_Result_t start_refusal;          // .status != DMA_OK makes dma_start refuse

static uint32_t wait_calls;
static uint32_t cr3_at_wait[2];
static bool wait_result;

Dma_Result_t __real_dma_start(Dma_t *, uintptr_t, uint8_t *, uint16_t);

Dma_Result_t __wrap_dma_start(Dma_t *dma, const uintptr_t peripheral, uint8_t *memory, const uint16_t count) {
    start_calls++;
    start_peripheral = peripheral;
    start_memory = memory;
    start_count = count;
    cr3_at_start = usart.CR3;

    if (start_refusal.status != DMA_OK) {
        return start_refusal;
    }

    return __real_dma_start(dma, peripheral, memory, count);
}

bool __wrap_common_wait_for(
    const volatile uint32_t *reg, const uint32_t mask, const uint32_t value, const uint32_t countdown
) {
    (void)reg; (void)mask; (void)value; (void)countdown;

    if (wait_calls < 2u) {
        cr3_at_wait[wait_calls] = usart.CR3;
    }
    wait_calls++;

    return wait_result;
}

static Dma_Config rx_config(void) {
    return (Dma_Config){.channel = 4u, .direction = DMA_DIR_PERIPHERAL_TO_MEMORY, .circular = true,
                        .priority = DMA_PRIORITY_MEDIUM, .irq = 0u};
}

static Dma_Config tx_config(void) {
    return (Dma_Config){.channel = 4u, .direction = DMA_DIR_MEMORY_TO_PERIPHERAL, .circular = false,
                        .priority = DMA_PRIORITY_MEDIUM, .irq = 0u};
}

static void init_streams(const Dma_Config rx, const Dma_Config tx) {
    TEST_ASSERT_EQUAL(DMA_OK, dma_init(&rx_dma, &controller, &rx_stream, 5u, &rx).status);
    TEST_ASSERT_EQUAL(DMA_OK, dma_init(&tx_dma, &controller, &tx_stream, 6u, &tx).status);
}

void setUp(void) {
    memset(&usart, 0, sizeof usart);
    memset(&controller, 0, sizeof controller);
    memset(&rx_stream, 0, sizeof rx_stream);
    memset(&tx_stream, 0, sizeof tx_stream);
    memset(buffer, 0, sizeof buffer);
    uart = (Uart_t){.regs = &usart};

    start_calls = 0u;
    start_peripheral = 0u;
    start_memory = nullptr;
    start_count = 0u;
    cr3_at_start = 0xFFFFFFFFu;
    start_refusal = (Dma_Result_t){.status = DMA_OK};
    wait_calls = 0u;
    cr3_at_wait[0] = cr3_at_wait[1] = 0xFFFFFFFFu;
    wait_result = true;

    init_streams(rx_config(), tx_config());
    TEST_ASSERT_EQUAL(UART_DMA_OK, uart_dma_init(&pair, &uart, &rx_dma, &tx_dma).status);
}

void tearDown(void) {}

/* ---- uart_dma_init ---------------------------------------------------- */

void test_init_pairs_the_uart_with_both_streams(void) {
    Uart_Dma_t out = {0};

    const Uart_Dma_Result_t result = uart_dma_init(&out, &uart, &rx_dma, &tx_dma);

    TEST_ASSERT_EQUAL(UART_DMA_OK, result.status);
    TEST_ASSERT_EQUAL(UART_DMA_OP_INIT, result.operation);
    TEST_ASSERT_EQUAL_PTR(&uart, out.uart);
    TEST_ASSERT_EQUAL_PTR(&rx_dma, out.rx);
    TEST_ASSERT_EQUAL_PTR(&tx_dma, out.tx);
    TEST_ASSERT_EQUAL_UINT16(0u, out.rx_size);
}

void test_init_accepts_a_receive_stream_alone(void) {
    Uart_Dma_t out = {0};

    TEST_ASSERT_EQUAL(UART_DMA_OK, uart_dma_init(&out, &uart, &rx_dma, nullptr).status);
    TEST_ASSERT_NOT_NULL(out.rx);
    TEST_ASSERT_NULL(out.tx);
}

void test_init_accepts_a_transmit_stream_alone(void) {
    Uart_Dma_t out = {0};

    TEST_ASSERT_EQUAL(UART_DMA_OK, uart_dma_init(&out, &uart, nullptr, &tx_dma).status);
    TEST_ASSERT_NULL(out.rx);
    TEST_ASSERT_NOT_NULL(out.tx);
}

void test_init_touches_no_register(void) {
    const USART_TypeDef usart_before = usart;
    const DMA_Stream_TypeDef rx_before = rx_stream;

    (void)uart_dma_init(&pair, &uart, &rx_dma, &tx_dma);

    TEST_ASSERT_EQUAL_MEMORY(&usart_before, &usart, sizeof usart);
    TEST_ASSERT_EQUAL_MEMORY(&rx_before, &rx_stream, sizeof rx_stream);
}

void test_init_with_a_null_output_or_uart_fails_with_null(void) {
    Uart_Dma_t out = {0};

    TEST_ASSERT_EQUAL(UART_DMA_ERR_NULL, uart_dma_init(nullptr, &uart, &rx_dma, &tx_dma).status);
    TEST_ASSERT_EQUAL(UART_DMA_ERR_NULL, uart_dma_init(&out, nullptr, &rx_dma, &tx_dma).status);
}

void test_init_without_any_stream_fails_with_no_stream(void) {
    Uart_Dma_t out = {0};

    const Uart_Dma_Result_t result = uart_dma_init(&out, &uart, nullptr, nullptr);

    TEST_ASSERT_EQUAL(UART_DMA_ERR_NO_STREAM, result.status);
    TEST_ASSERT_EQUAL(UART_DMA_OP_INIT, result.operation);
    TEST_ASSERT_NOT_EQUAL_UINT32(0u, result.line);
}

void test_init_rejects_a_receive_stream_that_does_not_read_the_peripheral(void) {
    Dma_Config wrong = rx_config();
    wrong.direction = DMA_DIR_MEMORY_TO_PERIPHERAL;
    init_streams(wrong, tx_config());

    const Uart_Dma_Result_t result = uart_dma_init(&pair, &uart, &rx_dma, &tx_dma);

    TEST_ASSERT_EQUAL(UART_DMA_ERR_CONFIG, result.status);
    TEST_ASSERT_EQUAL_UINT32(UART_DMA_RX, result.code);
}

void test_init_rejects_a_receive_stream_that_is_not_circular(void) {
    Dma_Config wrong = rx_config();
    wrong.circular = false;
    init_streams(wrong, tx_config());

    const Uart_Dma_Result_t result = uart_dma_init(&pair, &uart, &rx_dma, &tx_dma);

    TEST_ASSERT_EQUAL(UART_DMA_ERR_CONFIG, result.status);
    TEST_ASSERT_EQUAL_UINT32(UART_DMA_RX, result.code);
}

void test_init_rejects_a_transmit_stream_that_does_not_write_the_peripheral(void) {
    Dma_Config wrong = tx_config();
    wrong.direction = DMA_DIR_PERIPHERAL_TO_MEMORY;
    init_streams(rx_config(), wrong);

    const Uart_Dma_Result_t result = uart_dma_init(&pair, &uart, &rx_dma, &tx_dma);

    TEST_ASSERT_EQUAL(UART_DMA_ERR_CONFIG, result.status);
    TEST_ASSERT_EQUAL_UINT32(UART_DMA_TX, result.code);
}

void test_init_rejects_a_transmit_stream_that_is_circular(void) {
    Dma_Config wrong = tx_config();
    wrong.circular = true;
    init_streams(rx_config(), wrong);

    const Uart_Dma_Result_t result = uart_dma_init(&pair, &uart, &rx_dma, &tx_dma);

    TEST_ASSERT_EQUAL(UART_DMA_ERR_CONFIG, result.status);
    TEST_ASSERT_EQUAL_UINT32(UART_DMA_TX, result.code);
}

void test_init_that_fails_leaves_the_output_as_it_was(void) {
    Uart_Dma_t out = {.uart = &uart, .rx_size = 7u};
    Dma_Config wrong = rx_config();
    wrong.circular = false;
    init_streams(wrong, tx_config());

    TEST_ASSERT_NOT_EQUAL(UART_DMA_OK, uart_dma_init(&out, &uart, &rx_dma, &tx_dma).status);

    TEST_ASSERT_EQUAL_PTR(&uart, out.uart);
    TEST_ASSERT_NULL(out.rx);
    TEST_ASSERT_EQUAL_UINT16(7u, out.rx_size);
}

/* ---- uart_dma_rx_start ------------------------------------------------ */

void test_rx_start_starts_the_stream_on_the_data_register_and_the_buffer(void) {
    const Uart_Dma_Result_t result = uart_dma_rx_start(&pair, buffer, RX_SIZE);

    TEST_ASSERT_EQUAL(UART_DMA_OK, result.status);
    TEST_ASSERT_EQUAL(UART_DMA_OP_RX_START, result.operation);
    TEST_ASSERT_EQUAL_UINT32(1u, start_calls);
    TEST_ASSERT_EQUAL_UINT((uintptr_t)&usart.DR, start_peripheral);
    TEST_ASSERT_EQUAL_PTR(buffer, start_memory);
    TEST_ASSERT_EQUAL_UINT16(RX_SIZE, start_count);
    TEST_ASSERT_TRUE(dma_is_running(&rx_dma));
}

void test_rx_start_raises_the_receive_request_and_the_error_interrupt(void) {
    (void)uart_dma_rx_start(&pair, buffer, RX_SIZE);

    TEST_ASSERT_EQUAL_HEX32(CR3_RX, usart.CR3);
}

void test_rx_start_starts_the_stream_before_the_uart_asks_for_it(void) {
    (void)uart_dma_rx_start(&pair, buffer, RX_SIZE);

    TEST_ASSERT_EQUAL_HEX32(0u, cr3_at_start);
}

void test_rx_start_remembers_the_size_for_rx_head(void) {
    (void)uart_dma_rx_start(&pair, buffer, RX_SIZE);

    TEST_ASSERT_EQUAL_UINT16(RX_SIZE, pair.rx_size);
}

void test_rx_start_leaves_the_transmit_side_alone(void) {
    (void)uart_dma_rx_start(&pair, buffer, RX_SIZE);

    TEST_ASSERT_FALSE(dma_is_running(&tx_dma));
    TEST_ASSERT_EQUAL_HEX32(0u, usart.CR3 & CR3_DMAT);
}

void test_rx_start_without_a_receive_stream_fails_with_no_stream(void) {
    (void)uart_dma_init(&pair, &uart, nullptr, &tx_dma);

    const Uart_Dma_Result_t result = uart_dma_rx_start(&pair, buffer, RX_SIZE);

    TEST_ASSERT_EQUAL(UART_DMA_ERR_NO_STREAM, result.status);
    TEST_ASSERT_EQUAL(UART_DMA_OP_RX_START, result.operation);
    TEST_ASSERT_EQUAL_HEX32(0u, usart.CR3);
}

void test_rx_start_with_null_arguments_fails_with_null(void) {
    TEST_ASSERT_EQUAL(UART_DMA_ERR_NULL, uart_dma_rx_start(nullptr, buffer, RX_SIZE).status);
    TEST_ASSERT_EQUAL(UART_DMA_ERR_NULL, uart_dma_rx_start(&pair, nullptr, RX_SIZE).status);
    TEST_ASSERT_EQUAL_UINT32(0u, start_calls);
}

void test_rx_start_with_size_zero_fails_with_count(void) {
    const Uart_Dma_Result_t result = uart_dma_rx_start(&pair, buffer, 0u);

    TEST_ASSERT_EQUAL(UART_DMA_ERR_COUNT, result.status);
    TEST_ASSERT_EQUAL_UINT32(0u, start_calls);
    TEST_ASSERT_EQUAL_HEX32(0u, usart.CR3);
}

void test_rx_start_while_running_fails_with_busy_and_touches_nothing(void) {
    (void)uart_dma_rx_start(&pair, buffer, RX_SIZE);
    const uint32_t calls = start_calls;
    const DMA_Stream_TypeDef before = rx_stream;

    const Uart_Dma_Result_t result = uart_dma_rx_start(&pair, buffer, 8u);

    TEST_ASSERT_EQUAL(UART_DMA_ERR_BUSY, result.status);
    TEST_ASSERT_EQUAL_UINT32(calls, start_calls);
    TEST_ASSERT_EQUAL_MEMORY(&before, &rx_stream, sizeof rx_stream);
    TEST_ASSERT_EQUAL_UINT16(RX_SIZE, pair.rx_size);
}

void test_rx_start_when_the_dma_refuses_reports_its_status_and_raises_no_request(void) {
    start_refusal = (Dma_Result_t){.status = DMA_ERR_CONFIG};

    const Uart_Dma_Result_t result = uart_dma_rx_start(&pair, buffer, RX_SIZE);

    TEST_ASSERT_EQUAL(UART_DMA_ERR_DMA, result.status);
    TEST_ASSERT_EQUAL(UART_DMA_OP_RX_START, result.operation);
    TEST_ASSERT_EQUAL_UINT32(DMA_ERR_CONFIG, result.code);
    TEST_ASSERT_EQUAL_HEX32(0u, usart.CR3);
    TEST_ASSERT_EQUAL_UINT16(0u, pair.rx_size);
}

/* ---- uart_dma_rx_head ------------------------------------------------- */

void test_rx_head_is_zero_before_receiving_was_started(void) {
    TEST_ASSERT_EQUAL_UINT16(0u, uart_dma_rx_head(&pair));
}

void test_rx_head_is_zero_when_nothing_has_come_in(void) {
    (void)uart_dma_rx_start(&pair, buffer, RX_SIZE);

    TEST_ASSERT_EQUAL_UINT16(0u, uart_dma_rx_head(&pair));          // the count is still the size
}

void test_rx_head_is_how_many_bytes_the_stream_has_written(void) {
    (void)uart_dma_rx_start(&pair, buffer, RX_SIZE);

    rx_stream.NDTR = RX_SIZE - 5u;
    TEST_ASSERT_EQUAL_UINT16(5u, uart_dma_rx_head(&pair));

    rx_stream.NDTR = 1u;
    TEST_ASSERT_EQUAL_UINT16(RX_SIZE - 1u, uart_dma_rx_head(&pair));
}

void test_rx_head_wraps_to_zero_when_the_buffer_is_full(void) {
    (void)uart_dma_rx_start(&pair, buffer, RX_SIZE);

    rx_stream.NDTR = 0u;                // the instant before the count is reloaded

    TEST_ASSERT_EQUAL_UINT16(0u, uart_dma_rx_head(&pair));
}

void test_rx_head_of_null_or_without_a_receive_stream_is_zero(void) {
    TEST_ASSERT_EQUAL_UINT16(0u, uart_dma_rx_head(nullptr));

    (void)uart_dma_init(&pair, &uart, nullptr, &tx_dma);
    TEST_ASSERT_EQUAL_UINT16(0u, uart_dma_rx_head(&pair));
}

/* ---- uart_dma_tx_start / uart_dma_tx_busy ------------------------------ */

void test_tx_start_starts_the_stream_on_the_data_register_and_the_data(void) {
    const Uart_Dma_Result_t result = uart_dma_tx_start(&pair, message, sizeof message);

    TEST_ASSERT_EQUAL(UART_DMA_OK, result.status);
    TEST_ASSERT_EQUAL(UART_DMA_OP_TX_START, result.operation);
    TEST_ASSERT_EQUAL_UINT32(1u, start_calls);
    TEST_ASSERT_EQUAL_UINT((uintptr_t)&usart.DR, start_peripheral);
    TEST_ASSERT_EQUAL_PTR(message, start_memory);
    TEST_ASSERT_EQUAL_UINT16(sizeof message, start_count);
}

void test_tx_start_raises_the_transmit_request_only_after_the_stream_started(void) {
    (void)uart_dma_tx_start(&pair, message, sizeof message);

    TEST_ASSERT_EQUAL_HEX32(0u, cr3_at_start);
    TEST_ASSERT_EQUAL_HEX32(CR3_DMAT, usart.CR3);
}

void test_tx_busy_follows_the_stream(void) {
    TEST_ASSERT_FALSE(uart_dma_tx_busy(&pair));

    (void)uart_dma_tx_start(&pair, message, sizeof message);
    TEST_ASSERT_TRUE(uart_dma_tx_busy(&pair));

    tx_stream.CR &= ~0x1u;              // a normal transfer ends by the chip clearing EN
    TEST_ASSERT_FALSE(uart_dma_tx_busy(&pair));
}

void test_tx_busy_of_null_or_without_a_transmit_stream_is_false(void) {
    TEST_ASSERT_FALSE(uart_dma_tx_busy(nullptr));

    (void)uart_dma_init(&pair, &uart, &rx_dma, nullptr);
    TEST_ASSERT_FALSE(uart_dma_tx_busy(&pair));
}

void test_tx_start_while_running_fails_with_busy_and_touches_nothing(void) {
    (void)uart_dma_tx_start(&pair, message, sizeof message);
    const uint32_t calls = start_calls;
    const DMA_Stream_TypeDef before = tx_stream;

    const Uart_Dma_Result_t result = uart_dma_tx_start(&pair, message, 2u);

    TEST_ASSERT_EQUAL(UART_DMA_ERR_BUSY, result.status);
    TEST_ASSERT_EQUAL_UINT32(calls, start_calls);
    TEST_ASSERT_EQUAL_MEMORY(&before, &tx_stream, sizeof tx_stream);
}

void test_tx_start_can_run_again_once_the_transfer_ended(void) {
    (void)uart_dma_tx_start(&pair, message, sizeof message);
    tx_stream.CR &= ~0x1u;

    TEST_ASSERT_EQUAL(UART_DMA_OK, uart_dma_tx_start(&pair, message, 3u).status);
    TEST_ASSERT_EQUAL_UINT16(3u, start_count);
}

void test_tx_start_without_a_transmit_stream_fails_with_no_stream(void) {
    (void)uart_dma_init(&pair, &uart, &rx_dma, nullptr);

    TEST_ASSERT_EQUAL(UART_DMA_ERR_NO_STREAM, uart_dma_tx_start(&pair, message, sizeof message).status);
    TEST_ASSERT_EQUAL_HEX32(0u, usart.CR3);
}

void test_tx_start_with_null_arguments_or_length_zero_fails(void) {
    TEST_ASSERT_EQUAL(UART_DMA_ERR_NULL, uart_dma_tx_start(nullptr, message, 1u).status);
    TEST_ASSERT_EQUAL(UART_DMA_ERR_NULL, uart_dma_tx_start(&pair, nullptr, 1u).status);
    TEST_ASSERT_EQUAL(UART_DMA_ERR_COUNT, uart_dma_tx_start(&pair, message, 0u).status);
    TEST_ASSERT_EQUAL_UINT32(0u, start_calls);
}

void test_tx_start_when_the_dma_refuses_reports_its_status_and_raises_no_request(void) {
    start_refusal = (Dma_Result_t){.status = DMA_ERR_BUSY};

    const Uart_Dma_Result_t result = uart_dma_tx_start(&pair, message, sizeof message);

    TEST_ASSERT_EQUAL(UART_DMA_ERR_DMA, result.status);
    TEST_ASSERT_EQUAL_UINT32(DMA_ERR_BUSY, result.code);
    TEST_ASSERT_EQUAL_HEX32(0u, usart.CR3);
}

/* ---- uart_dma_stop ---------------------------------------------------- */

void test_stop_stops_a_running_receive_and_drops_its_request_after_the_stream(void) {
    (void)uart_dma_init(&pair, &uart, &rx_dma, nullptr);
    (void)uart_dma_rx_start(&pair, buffer, RX_SIZE);

    const Uart_Dma_Result_t result = uart_dma_stop(&pair);

    TEST_ASSERT_EQUAL(UART_DMA_OK, result.status);
    TEST_ASSERT_EQUAL(UART_DMA_OP_STOP, result.operation);
    TEST_ASSERT_FALSE(dma_is_running(&rx_dma));
    TEST_ASSERT_EQUAL_UINT32(1u, wait_calls);
    TEST_ASSERT_EQUAL_HEX32(CR3_RX, cr3_at_wait[0]);                // still up while the stream stops
    TEST_ASSERT_EQUAL_HEX32(0u, usart.CR3);                         // gone afterwards
}

void test_stop_stops_a_running_transmit_and_drops_its_request_after_the_stream(void) {
    (void)uart_dma_init(&pair, &uart, nullptr, &tx_dma);
    (void)uart_dma_tx_start(&pair, message, sizeof message);

    TEST_ASSERT_EQUAL(UART_DMA_OK, uart_dma_stop(&pair).status);

    TEST_ASSERT_FALSE(dma_is_running(&tx_dma));
    TEST_ASSERT_EQUAL_HEX32(CR3_DMAT, cr3_at_wait[0]);
    TEST_ASSERT_EQUAL_HEX32(0u, usart.CR3);
}

void test_stop_of_both_goes_receive_first_and_each_request_waits_for_its_own_stream(void) {
    (void)uart_dma_rx_start(&pair, buffer, RX_SIZE);
    (void)uart_dma_tx_start(&pair, message, sizeof message);

    TEST_ASSERT_EQUAL(UART_DMA_OK, uart_dma_stop(&pair).status);

    TEST_ASSERT_EQUAL_UINT32(2u, wait_calls);
    TEST_ASSERT_EQUAL_HEX32(CR3_RX | CR3_DMAT, cr3_at_wait[0]);     // receive stream stops, nothing dropped yet
    TEST_ASSERT_EQUAL_HEX32(CR3_DMAT, cr3_at_wait[1]);              // then the transmit stream, receive request gone
    TEST_ASSERT_EQUAL_HEX32(0u, usart.CR3);
}

void test_stop_with_nothing_running_is_fine_and_leaves_cr3_clear(void) {
    TEST_ASSERT_EQUAL(UART_DMA_OK, uart_dma_stop(&pair).status);
    TEST_ASSERT_EQUAL_HEX32(0u, usart.CR3);
}

void test_stop_keeps_the_request_up_when_the_stream_does_not_stop(void) {
    (void)uart_dma_init(&pair, &uart, &rx_dma, nullptr);
    (void)uart_dma_rx_start(&pair, buffer, RX_SIZE);
    wait_result = false;

    const Uart_Dma_Result_t result = uart_dma_stop(&pair);

    TEST_ASSERT_EQUAL(UART_DMA_ERR_DMA, result.status);
    TEST_ASSERT_EQUAL(UART_DMA_OP_STOP, result.operation);
    TEST_ASSERT_EQUAL_UINT32(DMA_ERR_TIMEOUT, result.code);
    TEST_ASSERT_EQUAL_HEX32(CR3_RX, usart.CR3);
}

void test_stop_gives_up_at_the_first_stream_that_does_not_stop(void) {
    (void)uart_dma_rx_start(&pair, buffer, RX_SIZE);
    (void)uart_dma_tx_start(&pair, message, sizeof message);
    wait_result = false;

    TEST_ASSERT_EQUAL(UART_DMA_ERR_DMA, uart_dma_stop(&pair).status);

    TEST_ASSERT_EQUAL_UINT32(1u, wait_calls);                       // the transmit stream was not tried
    TEST_ASSERT_EQUAL_HEX32(CR3_RX | CR3_DMAT, usart.CR3);
}

void test_stop_with_null_fails_with_null(void) {
    TEST_ASSERT_EQUAL(UART_DMA_ERR_NULL, uart_dma_stop(nullptr).status);
}

int main(void) {
    UNITY_BEGIN();

    RUN_TEST(test_init_pairs_the_uart_with_both_streams);
    RUN_TEST(test_init_accepts_a_receive_stream_alone);
    RUN_TEST(test_init_accepts_a_transmit_stream_alone);
    RUN_TEST(test_init_touches_no_register);
    RUN_TEST(test_init_with_a_null_output_or_uart_fails_with_null);
    RUN_TEST(test_init_without_any_stream_fails_with_no_stream);
    RUN_TEST(test_init_rejects_a_receive_stream_that_does_not_read_the_peripheral);
    RUN_TEST(test_init_rejects_a_receive_stream_that_is_not_circular);
    RUN_TEST(test_init_rejects_a_transmit_stream_that_does_not_write_the_peripheral);
    RUN_TEST(test_init_rejects_a_transmit_stream_that_is_circular);
    RUN_TEST(test_init_that_fails_leaves_the_output_as_it_was);

    RUN_TEST(test_rx_start_starts_the_stream_on_the_data_register_and_the_buffer);
    RUN_TEST(test_rx_start_raises_the_receive_request_and_the_error_interrupt);
    RUN_TEST(test_rx_start_starts_the_stream_before_the_uart_asks_for_it);
    RUN_TEST(test_rx_start_remembers_the_size_for_rx_head);
    RUN_TEST(test_rx_start_leaves_the_transmit_side_alone);
    RUN_TEST(test_rx_start_without_a_receive_stream_fails_with_no_stream);
    RUN_TEST(test_rx_start_with_null_arguments_fails_with_null);
    RUN_TEST(test_rx_start_with_size_zero_fails_with_count);
    RUN_TEST(test_rx_start_while_running_fails_with_busy_and_touches_nothing);
    RUN_TEST(test_rx_start_when_the_dma_refuses_reports_its_status_and_raises_no_request);

    RUN_TEST(test_rx_head_is_zero_before_receiving_was_started);
    RUN_TEST(test_rx_head_is_zero_when_nothing_has_come_in);
    RUN_TEST(test_rx_head_is_how_many_bytes_the_stream_has_written);
    RUN_TEST(test_rx_head_wraps_to_zero_when_the_buffer_is_full);
    RUN_TEST(test_rx_head_of_null_or_without_a_receive_stream_is_zero);

    RUN_TEST(test_tx_start_starts_the_stream_on_the_data_register_and_the_data);
    RUN_TEST(test_tx_start_raises_the_transmit_request_only_after_the_stream_started);
    RUN_TEST(test_tx_busy_follows_the_stream);
    RUN_TEST(test_tx_busy_of_null_or_without_a_transmit_stream_is_false);
    RUN_TEST(test_tx_start_while_running_fails_with_busy_and_touches_nothing);
    RUN_TEST(test_tx_start_can_run_again_once_the_transfer_ended);
    RUN_TEST(test_tx_start_without_a_transmit_stream_fails_with_no_stream);
    RUN_TEST(test_tx_start_with_null_arguments_or_length_zero_fails);
    RUN_TEST(test_tx_start_when_the_dma_refuses_reports_its_status_and_raises_no_request);

    RUN_TEST(test_stop_stops_a_running_receive_and_drops_its_request_after_the_stream);
    RUN_TEST(test_stop_stops_a_running_transmit_and_drops_its_request_after_the_stream);
    RUN_TEST(test_stop_of_both_goes_receive_first_and_each_request_waits_for_its_own_stream);
    RUN_TEST(test_stop_with_nothing_running_is_fine_and_leaves_cr3_clear);
    RUN_TEST(test_stop_keeps_the_request_up_when_the_stream_does_not_stop);
    RUN_TEST(test_stop_gives_up_at_the_first_stream_that_does_not_stop);
    RUN_TEST(test_stop_with_null_fails_with_null);

    return UNITY_END();
}
