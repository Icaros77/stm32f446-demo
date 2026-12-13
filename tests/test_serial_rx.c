//
// Tests for the interrupt-driven receive path of the UART:
//   serial_init (the receive half), serial_irq(Serial_t *) and serial_read(Serial_t *, uint8_t *, size_t)
//
// Test naming convention:  test_<function>_<situation>_<what must be true>
//
// The "hardware" is a fake USART_TypeDef: the test sets SR and DR, calls the
// handler, and looks at the ring buffer and the counters. A fake cannot clear
// RXNE when DR is read, so every call to receive() sets SR and DR again.
// (That SR is read before DR, which is what clears the flags on the real chip,
// can only be checked on the board.)
//
// Register bits are literals worked out from the reference manual:
//   CR1: RXNEIE = bit 5 (0x20), TXEIE = bit 7 (0x80), UE|TE|RE = 0x200C
//   SR : PE 0x01, FE 0x02, NF 0x04, ORE 0x08, IDLE 0x10, RXNE 0x20, TC 0x40, TXE 0x80
//
// Rules these tests define for serial_irq(u):
//  - runs only if RXNE or ORE is set (the two flags that raise the interrupt)
//  - no error flag -> the low 8 bits of DR go into the ring buffer
//  - ring buffer full -> the byte is dropped, rx_dropped goes up
//  - PE / FE / NF / ORE set -> the byte is NOT stored, and each set flag
//    increments its own counter (rx_parity / rx_framing / rx_noise / rx_overruns)
//  - TXE, TC and IDLE are ignored
//  - it never writes a register

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "unity.h"
#include "serial.h"

#define SR_PE     0x01u
#define SR_FE     0x02u
#define SR_NF     0x04u
#define SR_ORE    0x08u
#define SR_IDLE   0x10u
#define SR_RXNE   0x20u
#define SR_TC     0x40u
#define SR_TXE    0x80u

#define CR1_UE_TE_RE    0x200Cu
#define CR1_RXNEIE      0x0020u
#define CR1_TXEIE       0x0080u

static USART_TypeDef regs;
static Uart_t lean;
static Serial_t u;
static uint8_t rx_store[256];
static uint8_t tx_store[256];
#define RX_SIZE ((uint32_t)sizeof rx_store)
#define TX_SIZE ((uint32_t)sizeof tx_store)

static void init_serial(void) {
    TEST_ASSERT_EQUAL(SERIAL_OK, serial_init(&u, &lean, rx_store, RX_SIZE, tx_store, TX_SIZE).status);
}

void setUp(void) {
    regs = (USART_TypeDef){0};
    lean = (Uart_t){.regs = &regs};
    memset(&u, 0xA5, sizeof u);          // garbage, so init has to set everything
}

void tearDown(void) {}

static void start(void) {
    regs.CR1 = CR1_UE_TE_RE;
    init_serial();
}

static void receive(uint32_t sr, uint32_t dr) {
    regs.SR = sr;
    regs.DR = dr;
    serial_irq(&u);
}

static void expect_counters(uint32_t dropped, uint32_t overruns, uint32_t framing,
                            uint32_t noise, uint32_t parity) {
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(dropped,  u.stats.dropped,  "rx_dropped");
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(overruns, u.stats.overruns, "rx_overruns");
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(framing,  u.stats.framing,  "rx_framing");
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(noise,    u.stats.noise,    "rx_noise");
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(parity,   u.stats.parity,   "rx_parity");
}

static void expect_next_byte(uint8_t expected) {
    uint8_t out = 0x55;
    TEST_ASSERT_TRUE((serial_read(&u, &out, 1u) == 1u));
    TEST_ASSERT_EQUAL_HEX8(expected, out);
}

/* ---------------------------------------------------------------- */
/* serial_init (rx)                                                      */
/* ---------------------------------------------------------------- */

void test_rx_init_sets_rxneie_and_keeps_the_other_cr1_bits(void) {
    regs.CR1 = CR1_UE_TE_RE;
    init_serial();
    TEST_ASSERT_EQUAL_HEX32(CR1_UE_TE_RE | CR1_RXNEIE, regs.CR1);     // 0x202C
}

void test_rx_init_does_not_enable_the_transmit_interrupt(void) {
    regs.CR1 = CR1_UE_TE_RE;
    init_serial();
    TEST_ASSERT_EQUAL_HEX32(0u, regs.CR1 & CR1_TXEIE);
}

void test_rx_init_does_not_touch_any_other_register(void) {
    regs.BRR = 0x187u;
    regs.CR1 = CR1_UE_TE_RE;
    regs.CR2 = 0x0000u;
    regs.CR3 = 0x0000u;
    regs.SR  = 0xF0u;
    regs.DR  = 0x55u;
    USART_TypeDef expected = regs;
    expected.CR1 |= CR1_RXNEIE;

    init_serial();

    TEST_ASSERT_EQUAL_MEMORY(&expected, &regs, sizeof regs);
}

void test_rx_init_remembers_the_register_block(void) {
    start();
    TEST_ASSERT_TRUE(u.uart == &lean);
}

void test_rx_init_starts_with_an_empty_buffer_and_all_counters_at_zero(void) {
    start();                                       // u was filled with 0xA5 garbage in setUp
    TEST_ASSERT_EQUAL_UINT32(0u, ring_buffer_count(&u.rx));
    expect_counters(0, 0, 0, 0, 0);
}

void test_rx_init_on_a_uart_in_use_clears_the_data_and_the_counters(void) {
    start();
    receive(SR_RXNE, 0x41);
    receive(SR_RXNE | SR_FE, 0x42);
    receive(SR_RXNE, 0x43);

    start();

    uint8_t out = 0x55;
    TEST_ASSERT_EQUAL_UINT32(0u, ring_buffer_count(&u.rx));
    TEST_ASSERT_FALSE((serial_read(&u, &out, 1u) == 1u));
    expect_counters(0, 0, 0, 0, 0);
}

/* ---------------------------------------------------------------- */
/* serial_irq: good bytes                                      */
/* ---------------------------------------------------------------- */

void test_irq_handler_rxne_stores_the_byte_in_the_buffer(void) {
    start();
    receive(SR_RXNE, 0x41);
    TEST_ASSERT_EQUAL_UINT32(1u, ring_buffer_count(&u.rx));
    expect_next_byte(0x41);
    expect_counters(0, 0, 0, 0, 0);
}

void test_irq_handler_only_the_low_8_bits_of_dr_are_stored(void) {
    start();
    receive(SR_RXNE, 0x1A5);                     // DR is 9 bits wide
    expect_next_byte(0xA5);
}

void test_irq_handler_every_byte_value_is_stored_unchanged(void) {
    static const uint8_t values[] = {0x00, 0x01, 0x7F, 0x80, 0xFF};
    start();
    for (uint32_t i = 0; i < sizeof values; i++) {
        receive(SR_RXNE, values[i]);
    }
    for (uint32_t i = 0; i < sizeof values; i++) {
        expect_next_byte(values[i]);
    }
}

void test_irq_handler_several_interrupts_come_out_in_order(void) {
    start();
    for (uint8_t b = 10; b < 15; b++) {
        receive(SR_RXNE, b);
    }
    TEST_ASSERT_EQUAL_UINT32(5u, ring_buffer_count(&u.rx));
    for (uint8_t b = 10; b < 15; b++) {
        expect_next_byte(b);
    }
}

void test_irq_handler_idle_tc_and_txe_next_to_rxne_are_not_errors(void) {
    start();
    receive(SR_RXNE | SR_IDLE | SR_TC | SR_TXE, 0x41);
    expect_next_byte(0x41);
    expect_counters(0, 0, 0, 0, 0);
}

/* ---------------------------------------------------------------- */
/* serial_irq: nothing to do                                   */
/* ---------------------------------------------------------------- */

void test_irq_handler_no_flags_at_all_stores_nothing(void) {
    start();
    receive(0u, 0x41);
    TEST_ASSERT_EQUAL_UINT32(0u, ring_buffer_count(&u.rx));
    expect_counters(0, 0, 0, 0, 0);
}

void test_irq_handler_txe_tc_and_idle_without_rxne_store_nothing(void) {
    start();
    receive(SR_TXE | SR_TC | SR_IDLE, 0x41);
    TEST_ASSERT_EQUAL_UINT32(0u, ring_buffer_count(&u.rx));
    expect_counters(0, 0, 0, 0, 0);
}

void test_irq_handler_never_writes_a_register(void) {
    start();
    regs.SR = SR_RXNE | SR_FE;
    regs.DR = 0x41;
    USART_TypeDef before = regs;

    serial_irq(&u);

    TEST_ASSERT_EQUAL_MEMORY(&before, &regs, sizeof regs);
}

/* ---------------------------------------------------------------- */
/* serial_irq: error flags                                     */
/* ---------------------------------------------------------------- */

typedef struct {
    uint32_t flag;
    uint32_t dropped, overruns, framing, noise, parity;   // expected counters afterwards
    const char *name;
} error_case_t;

static const error_case_t error_cases[] = {
    {SR_PE,  0, 0, 0, 0, 1, "parity error"},
    {SR_FE,  0, 0, 1, 0, 0, "framing error"},
    {SR_NF,  0, 0, 0, 1, 0, "noise"},
    {SR_ORE, 0, 1, 0, 0, 0, "overrun"},
};

void test_irq_handler_each_error_flag_with_rxne_counts_itself_and_stores_nothing(void) {
    for (uint32_t i = 0; i < sizeof error_cases / sizeof error_cases[0]; i++) {
        start();
        receive(SR_RXNE | error_cases[i].flag, 0x41);

        TEST_ASSERT_EQUAL_UINT32_MESSAGE(0u, ring_buffer_count(&u.rx), error_cases[i].name);
        expect_counters(error_cases[i].dropped, error_cases[i].overruns, error_cases[i].framing,
                        error_cases[i].noise, error_cases[i].parity);
    }
}

void test_irq_handler_overrun_alone_without_rxne_is_counted_and_stores_nothing(void) {
    // ORE raises the interrupt by itself too
    start();
    receive(SR_ORE, 0x41);
    TEST_ASSERT_EQUAL_UINT32(0u, ring_buffer_count(&u.rx));
    expect_counters(0, 1, 0, 0, 0);
}

void test_irq_handler_two_error_flags_at_once_count_each_one(void) {
    start();
    receive(SR_RXNE | SR_FE | SR_ORE, 0x41);
    TEST_ASSERT_EQUAL_UINT32(0u, ring_buffer_count(&u.rx));
    expect_counters(0, 1, 1, 0, 0);
}

void test_irq_handler_counters_accumulate_over_several_interrupts(void) {
    start();
    receive(SR_RXNE | SR_FE, 0x41);
    receive(SR_RXNE | SR_FE, 0x42);
    receive(SR_RXNE | SR_FE, 0x43);
    receive(SR_RXNE | SR_NF, 0x44);
    expect_counters(0, 0, 3, 1, 0);
}

void test_irq_handler_a_damaged_byte_between_good_ones_leaves_the_good_ones_in_order(void) {
    start();
    receive(SR_RXNE, 0x41);
    receive(SR_RXNE | SR_FE, 0x42);
    receive(SR_RXNE, 0x43);

    TEST_ASSERT_EQUAL_UINT32(2u, ring_buffer_count(&u.rx));
    expect_next_byte(0x41);
    expect_next_byte(0x43);
}

/* ---------------------------------------------------------------- */
/* serial_irq: buffer full                                     */
/* ---------------------------------------------------------------- */

static void fill_the_buffer(void) {
    for (uint32_t i = 0; i < RX_SIZE; i++) {
        receive(SR_RXNE, (uint8_t)i);
    }
}

void test_irq_handler_a_full_buffer_drops_the_new_byte_and_counts_it(void) {
    start();
    fill_the_buffer();
    TEST_ASSERT_EQUAL_UINT32(RX_SIZE, ring_buffer_count(&u.rx));
    expect_counters(0, 0, 0, 0, 0);

    receive(SR_RXNE, 0xEE);

    TEST_ASSERT_EQUAL_UINT32(RX_SIZE, ring_buffer_count(&u.rx));
    expect_counters(1, 0, 0, 0, 0);
}

void test_irq_handler_a_full_buffer_keeps_all_the_older_bytes_in_order(void) {
    start();
    fill_the_buffer();
    receive(SR_RXNE, 0xEE);
    receive(SR_RXNE, 0xEF);

    for (uint32_t i = 0; i < RX_SIZE; i++) {
        expect_next_byte((uint8_t)i);
    }
    TEST_ASSERT_EQUAL_UINT32(0u, ring_buffer_count(&u.rx));
    expect_counters(2, 0, 0, 0, 0);
}

void test_irq_handler_after_the_main_loop_pops_a_byte_there_is_room_for_exactly_one(void) {
    start();
    fill_the_buffer();
    expect_next_byte(0x00);

    receive(SR_RXNE, 0xAA);                       // accepted
    receive(SR_RXNE, 0xBB);                       // full again: dropped

    expect_counters(1, 0, 0, 0, 0);
    TEST_ASSERT_EQUAL_UINT32(RX_SIZE, ring_buffer_count(&u.rx));
}

void test_irq_handler_a_damaged_byte_on_a_full_buffer_is_an_error_not_a_drop(void) {
    start();
    fill_the_buffer();
    receive(SR_RXNE | SR_FE, 0xEE);
    expect_counters(0, 0, 1, 0, 0);
}

/* ---------------------------------------------------------------- */
/* serial_read                                     */
/* ---------------------------------------------------------------- */

void test_rx_pop_on_an_empty_uart_returns_false_and_leaves_out_alone(void) {
    start();
    uint8_t out = 0xAB;
    TEST_ASSERT_FALSE((serial_read(&u, &out, 1u) == 1u));
    TEST_ASSERT_EQUAL_HEX8(0xAB, out);
}

void test_rx_pop_after_the_last_byte_returns_false_again(void) {
    start();
    receive(SR_RXNE, 0x41);
    expect_next_byte(0x41);

    uint8_t out = 0xAB;
    TEST_ASSERT_FALSE((serial_read(&u, &out, 1u) == 1u));
    TEST_ASSERT_EQUAL_HEX8(0xAB, out);
}

void test_rx_count_follows_the_interrupts_and_the_pops(void) {
    start();
    TEST_ASSERT_EQUAL_UINT32(0u, ring_buffer_count(&u.rx));
    receive(SR_RXNE, 1);
    receive(SR_RXNE, 2);
    receive(SR_RXNE, 3);
    TEST_ASSERT_EQUAL_UINT32(3u, ring_buffer_count(&u.rx));
    expect_next_byte(1);
    TEST_ASSERT_EQUAL_UINT32(2u, ring_buffer_count(&u.rx));
    expect_next_byte(2);
    expect_next_byte(3);
    TEST_ASSERT_EQUAL_UINT32(0u, ring_buffer_count(&u.rx));
}

int main(void) {
    UNITY_BEGIN();

    RUN_TEST(test_rx_init_sets_rxneie_and_keeps_the_other_cr1_bits);
    RUN_TEST(test_rx_init_does_not_enable_the_transmit_interrupt);
    RUN_TEST(test_rx_init_does_not_touch_any_other_register);
    RUN_TEST(test_rx_init_remembers_the_register_block);
    RUN_TEST(test_rx_init_starts_with_an_empty_buffer_and_all_counters_at_zero);
    RUN_TEST(test_rx_init_on_a_uart_in_use_clears_the_data_and_the_counters);

    RUN_TEST(test_irq_handler_rxne_stores_the_byte_in_the_buffer);
    RUN_TEST(test_irq_handler_only_the_low_8_bits_of_dr_are_stored);
    RUN_TEST(test_irq_handler_every_byte_value_is_stored_unchanged);
    RUN_TEST(test_irq_handler_several_interrupts_come_out_in_order);
    RUN_TEST(test_irq_handler_idle_tc_and_txe_next_to_rxne_are_not_errors);

    RUN_TEST(test_irq_handler_no_flags_at_all_stores_nothing);
    RUN_TEST(test_irq_handler_txe_tc_and_idle_without_rxne_store_nothing);
    RUN_TEST(test_irq_handler_never_writes_a_register);

    RUN_TEST(test_irq_handler_each_error_flag_with_rxne_counts_itself_and_stores_nothing);
    RUN_TEST(test_irq_handler_overrun_alone_without_rxne_is_counted_and_stores_nothing);
    RUN_TEST(test_irq_handler_two_error_flags_at_once_count_each_one);
    RUN_TEST(test_irq_handler_counters_accumulate_over_several_interrupts);
    RUN_TEST(test_irq_handler_a_damaged_byte_between_good_ones_leaves_the_good_ones_in_order);

    RUN_TEST(test_irq_handler_a_full_buffer_drops_the_new_byte_and_counts_it);
    RUN_TEST(test_irq_handler_a_full_buffer_keeps_all_the_older_bytes_in_order);
    RUN_TEST(test_irq_handler_after_the_main_loop_pops_a_byte_there_is_room_for_exactly_one);
    RUN_TEST(test_irq_handler_a_damaged_byte_on_a_full_buffer_is_an_error_not_a_drop);

    RUN_TEST(test_rx_pop_on_an_empty_uart_returns_false_and_leaves_out_alone);
    RUN_TEST(test_rx_pop_after_the_last_byte_returns_false_again);
    RUN_TEST(test_rx_count_follows_the_interrupts_and_the_pops);

    return UNITY_END();
}
