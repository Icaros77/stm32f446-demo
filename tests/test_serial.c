//
// Tests for the parts of serial that are about its interface rather than one interrupt flag:
// init, the span read and write, the counters snapshot, flush, and the race between serial_write
// and the transmit interrupt.
//
// The "hardware" is a fake USART_TypeDef, as in test_serial_rx.c and test_serial_tx.c. The rings
// are small (8 bytes) so that "full" is one call away.
//
// Register bits:
//   CR1: RXNEIE 0x20, TXEIE 0x80, UE|TE|RE 0x200C
//   SR : PE 0x01, FE 0x02, NF 0x04, ORE 0x08, RXNE 0x20, TC 0x40, TXE 0x80

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "serial.h"

#define SR_FE     0x02u
#define SR_ORE    0x08u
#define SR_RXNE   0x20u
#define SR_TC     0x40u
#define SR_TXE    0x80u

#define CR1_UE_TE_RE    0x200Cu
#define CR1_RXNEIE      0x0020u
#define CR1_TXEIE       0x0080u

#define RING 8u

static USART_TypeDef regs;
static Uart_t lean;
static Serial_t s;
static uint8_t rx_store[RING];
static uint8_t tx_store[RING];

// serial_irq's call to uart_irq_disable passes through here, so a test can play the part of
// serial_write running at that very moment
static void (*on_disable)(void);

void __real_uart_irq_disable(Uart_t *uart, UART_IRQ irq);

void __wrap_uart_irq_disable(Uart_t *uart, const UART_IRQ irq) {

    if (on_disable != nullptr) {
        void (*hook)(void) = on_disable;
        on_disable = nullptr;
        hook();
    }

    __real_uart_irq_disable(uart, irq);
}

void setUp(void) {
    regs = (USART_TypeDef){0};
    lean = (Uart_t){.regs = &regs};
    memset(&s, 0xA5, sizeof s);
    on_disable = nullptr;
    regs.CR1 = CR1_UE_TE_RE;
}

void tearDown(void) {}

static void start(void) {
    TEST_ASSERT_EQUAL(SERIAL_OK, serial_init(&s, &lean, rx_store, RING, tx_store, RING).status);
}

static void receive(const uint32_t sr, const uint32_t dr) {
    regs.SR = sr;
    regs.DR = dr;
    serial_irq(&s);
}

/* ---- init ---- */

void test_init_with_null_arguments_fails_and_touches_no_register(void) {
    TEST_ASSERT_EQUAL(SERIAL_ERR_NULL, serial_init(nullptr, &lean, rx_store, RING, tx_store, RING).status);
    TEST_ASSERT_EQUAL(SERIAL_ERR_NULL, serial_init(&s, nullptr, rx_store, RING, tx_store, RING).status);
    TEST_ASSERT_EQUAL(SERIAL_ERR_NULL, serial_init(&s, &lean, nullptr, RING, tx_store, RING).status);
    TEST_ASSERT_EQUAL(SERIAL_ERR_NULL, serial_init(&s, &lean, rx_store, RING, nullptr, RING).status);
    TEST_ASSERT_EQUAL_HEX32(CR1_UE_TE_RE, regs.CR1);
}

void test_init_with_a_ring_size_that_is_not_a_power_of_two_fails(void) {
    const uint32_t bad[] = {0u, 3u, 6u, 12u, 100u};

    for (size_t i = 0u; i < sizeof bad / sizeof bad[0]; i++) {
        const Serial_Result_t rx = serial_init(&s, &lean, rx_store, bad[i], tx_store, RING);
        const Serial_Result_t tx = serial_init(&s, &lean, rx_store, RING, tx_store, bad[i]);

        TEST_ASSERT_EQUAL(SERIAL_ERR_STORAGE, rx.status);
        TEST_ASSERT_EQUAL(SERIAL_ERR_STORAGE, tx.status);
        TEST_ASSERT_EQUAL(SERIAL_OP_INIT, rx.operation);
        TEST_ASSERT_NOT_EQUAL_UINT32(0u, rx.line);
    }

    TEST_ASSERT_EQUAL_HEX32(CR1_UE_TE_RE, regs.CR1);        // the receive interrupt was never started
}

void test_init_success_result_is_clean_and_the_counters_start_at_zero(void) {
    const Serial_Result_t result = serial_init(&s, &lean, rx_store, RING, tx_store, RING);

    TEST_ASSERT_EQUAL(SERIAL_OK, result.status);
    TEST_ASSERT_EQUAL_UINT32(0u, result.code + result.line);

    const Serial_Stats_t stats = serial_stats(&s);
    TEST_ASSERT_EQUAL_UINT32(0u, stats.dropped + stats.overruns + stats.framing + stats.noise + stats.parity);
}

/* ---- serial_write ---- */

void test_write_queues_a_span_and_returns_how_many(void) {
    start();
    const uint8_t data[] = {1u, 2u, 3u, 4u};

    TEST_ASSERT_EQUAL_UINT32(4u, serial_write(&s, data, sizeof data));
    TEST_ASSERT_EQUAL_UINT32(4u, ring_buffer_count(&s.tx));
    TEST_ASSERT_EQUAL_HEX32(CR1_UE_TE_RE | CR1_RXNEIE | CR1_TXEIE, regs.CR1);
}

void test_write_larger_than_the_ring_queues_what_fits_and_says_so(void) {
    start();
    const uint8_t data[RING + 4u] = {0};

    TEST_ASSERT_EQUAL_UINT32(RING, serial_write(&s, data, sizeof data));
    TEST_ASSERT_EQUAL_UINT32(0u, serial_write(&s, data, 1u));        // full: nothing more goes in
}

void test_write_sends_the_bytes_in_order(void) {
    start();
    const uint8_t data[] = {0x11u, 0x22u, 0x33u};
    TEST_ASSERT_EQUAL_UINT32(3u, serial_write(&s, data, sizeof data));

    for (size_t i = 0u; i < sizeof data; i++) {
        regs.SR = SR_TXE;
        serial_irq(&s);
        TEST_ASSERT_EQUAL_HEX32(data[i], regs.DR);
    }
}

void test_write_of_nothing_does_not_start_the_transmit_interrupt(void) {
    start();
    const uint8_t data[] = {1u};

    TEST_ASSERT_EQUAL_UINT32(0u, serial_write(&s, data, 0u));
    TEST_ASSERT_EQUAL_UINT32(0u, serial_write(&s, nullptr, 4u));
    TEST_ASSERT_EQUAL_UINT32(0u, serial_write(nullptr, data, 1u));
    TEST_ASSERT_EQUAL_HEX32(0u, regs.CR1 & CR1_TXEIE);
}

/* ---- serial_read ---- */

void test_read_takes_what_is_there_up_to_len(void) {
    start();
    receive(SR_RXNE, 0x41u);
    receive(SR_RXNE, 0x42u);
    receive(SR_RXNE, 0x43u);
    uint8_t buf[8] = {0};

    TEST_ASSERT_EQUAL_UINT32(2u, serial_read(&s, buf, 2u));
    TEST_ASSERT_EQUAL_HEX8(0x41u, buf[0]);
    TEST_ASSERT_EQUAL_HEX8(0x42u, buf[1]);
    TEST_ASSERT_EQUAL_UINT32(1u, serial_read(&s, buf, sizeof buf));   // the third one, and no more
    TEST_ASSERT_EQUAL_HEX8(0x43u, buf[0]);
    TEST_ASSERT_EQUAL_UINT32(0u, serial_read(&s, buf, sizeof buf));
}

void test_read_with_len_zero_or_null_arguments_takes_nothing(void) {
    start();
    receive(SR_RXNE, 0x41u);
    uint8_t buf[1] = {0};

    TEST_ASSERT_EQUAL_UINT32(0u, serial_read(&s, buf, 0u));
    TEST_ASSERT_EQUAL_UINT32(0u, serial_read(&s, nullptr, 1u));
    TEST_ASSERT_EQUAL_UINT32(0u, serial_read(nullptr, buf, 1u));
    TEST_ASSERT_EQUAL_UINT32(1u, ring_buffer_count(&s.rx));              // still there
}

/* ---- stats ---- */

void test_stats_is_a_snapshot_of_what_the_interrupt_counted(void) {
    start();
    receive(SR_RXNE | SR_FE, 0x00u);
    receive(SR_ORE, 0x00u);
    receive(SR_ORE, 0x00u);
    for (uint32_t i = 0u; i < RING + 3u; i++) {
        receive(SR_RXNE, 0x55u);
    }

    const Serial_Stats_t stats = serial_stats(&s);

    TEST_ASSERT_EQUAL_UINT32(1u, stats.framing);
    TEST_ASSERT_EQUAL_UINT32(2u, stats.overruns);
    TEST_ASSERT_EQUAL_UINT32(3u, stats.dropped);
    TEST_ASSERT_EQUAL_UINT32(0u, stats.noise + stats.parity);

    receive(SR_ORE, 0x00u);
    TEST_ASSERT_EQUAL_UINT32(2u, stats.overruns);                        // the copy does not move
}

/* ---- flush ---- */

void test_flush_with_nothing_queued_and_tc_set_succeeds(void) {
    start();
    regs.SR = SR_TC;

    const Serial_Result_t result = serial_flush(&s, 10u);

    TEST_ASSERT_EQUAL(SERIAL_OK, result.status);
    TEST_ASSERT_EQUAL(SERIAL_OP_FLUSH, result.operation);
}

void test_flush_times_out_while_bytes_are_still_queued(void) {
    start();
    regs.SR = SR_TC;
    const uint8_t byte = 0x41u;
    TEST_ASSERT_EQUAL_UINT32(1u, serial_write(&s, &byte, 1u));           // nobody runs the interrupt

    const Serial_Result_t result = serial_flush(&s, 10u);

    TEST_ASSERT_EQUAL(SERIAL_ERR_TIMEOUT, result.status);
    TEST_ASSERT_EQUAL(SERIAL_OP_FLUSH, result.operation);
    TEST_ASSERT_NOT_EQUAL_UINT32(0u, result.line);
}

void test_flush_times_out_when_the_last_byte_never_leaves_the_wire(void) {
    start();
    regs.SR = SR_TXE;                                                    // ring empty, TC never comes

    const Serial_Result_t result = serial_flush(&s, 10u);

    TEST_ASSERT_EQUAL(SERIAL_ERR_TIMEOUT, result.status);
    TEST_ASSERT_EQUAL_HEX32(SR_TXE, result.code);                        // the uart's own code: the SR
}

void test_flush_succeeds_after_the_interrupt_drained_the_ring(void) {
    start();
    const uint8_t byte = 0x41u;
    TEST_ASSERT_EQUAL_UINT32(1u, serial_write(&s, &byte, 1u));
    regs.SR = SR_TXE;
    serial_irq(&s);                                                      // the byte goes to DR
    regs.SR = SR_TC;

    TEST_ASSERT_EQUAL(SERIAL_OK, serial_flush(&s, 10u).status);
}

void test_flush_null_serial_fails(void) {
    TEST_ASSERT_EQUAL(SERIAL_ERR_NULL, serial_flush(nullptr, 10u).status);
}

/* ---- the race between serial_write and the transmit interrupt ---- */

static void a_write_slips_in(void) {
    const uint8_t byte = 0x99u;

    // what serial_write does, at the worst moment: queue, then start the interrupt
    TEST_ASSERT_EQUAL_UINT32(1u, serial_write(&s, &byte, 1u));
}

void test_a_write_during_the_last_transmit_interrupt_is_not_stranded(void) {
    start();
    const uint8_t byte = 0x41u;
    TEST_ASSERT_EQUAL_UINT32(1u, serial_write(&s, &byte, 1u));

    // the interrupt sends the byte, sees an empty ring and is about to clear TXEIE ... when
    // serial_write queues another byte and sets TXEIE. The clear then undoes that start.
    on_disable = a_write_slips_in;
    regs.SR = SR_TXE;
    serial_irq(&s);

    TEST_ASSERT_EQUAL_UINT32(1u, ring_buffer_count(&s.tx));
    TEST_ASSERT_BITS_HIGH_MESSAGE(CR1_TXEIE, regs.CR1, "the queued byte has no interrupt to send it");
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_init_with_null_arguments_fails_and_touches_no_register);
    RUN_TEST(test_init_with_a_ring_size_that_is_not_a_power_of_two_fails);
    RUN_TEST(test_init_success_result_is_clean_and_the_counters_start_at_zero);
    RUN_TEST(test_write_queues_a_span_and_returns_how_many);
    RUN_TEST(test_write_larger_than_the_ring_queues_what_fits_and_says_so);
    RUN_TEST(test_write_sends_the_bytes_in_order);
    RUN_TEST(test_write_of_nothing_does_not_start_the_transmit_interrupt);
    RUN_TEST(test_read_takes_what_is_there_up_to_len);
    RUN_TEST(test_read_with_len_zero_or_null_arguments_takes_nothing);
    RUN_TEST(test_stats_is_a_snapshot_of_what_the_interrupt_counted);
    RUN_TEST(test_flush_with_nothing_queued_and_tc_set_succeeds);
    RUN_TEST(test_flush_times_out_while_bytes_are_still_queued);
    RUN_TEST(test_flush_times_out_when_the_last_byte_never_leaves_the_wire);
    RUN_TEST(test_flush_succeeds_after_the_interrupt_drained_the_ring);
    RUN_TEST(test_flush_null_serial_fails);
    RUN_TEST(test_a_write_during_the_last_transmit_interrupt_is_not_stranded);
    return UNITY_END();
}
