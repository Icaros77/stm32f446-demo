//
// Tests for the interrupt-driven transmit path of the UART:
//   serial_write(Serial_t *, const uint8_t *, size_t)  (here always one byte, see test_serial.c for spans)
//   and the TXE half of serial_irq(Serial_t *)
//
// Test naming convention:  test_<function>_<situation>_<what must be true>
//
// Register bits (reference manual):
//   CR1: RXNEIE = bit 5 (0x20), TXEIE = bit 7 (0x80), UE|TE|RE = 0x200C
//   SR : PE 0x01, FE 0x02, NF 0x04, ORE 0x08, IDLE 0x10, RXNE 0x20, TC 0x40, TXE 0x80
//
// Rules these tests define:
//  - serial_init: empties the transmit ring; TXEIE stays off until there is something to send
//  - serial_write: puts the byte in the ring and sets TXEIE (read-modify-write, other CR1
//    bits stay). Queues nothing and changes nothing if the ring is full. It never writes DR
//    itself: only the interrupt does.
//  - serial_irq, TXE half: acts only if TXEIE is set in CR1 AND TXE is set in SR.
//      ring not empty -> oldest byte goes to DR
//      ring empty after that (or already empty) -> TXEIE is cleared, nothing else
//  - TXE does not depend on the receive half: it is serviced even when RXNE and ORE
//    are clear
//
// The fake has one DR for both directions, so tests that mix receive and transmit
// in one call only assert what survives that.

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "serial.h"

#define SR_ORE    0x08u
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

// queue one byte, the way a caller with one byte does
static bool put(const uint8_t byte) {
    return serial_write(&u, &byte, 1u) == 1u;
}

// one transmit interrupt: TXE set, handler runs
static void tx_interrupt(void) {
    regs.SR = SR_TXE;
    serial_irq(&u);
}

/* ---------------------------------------------------------------- */
/* serial_init (tx)                                                      */
/* ---------------------------------------------------------------- */

void test_init_leaves_the_transmit_interrupt_off(void) {
    regs.CR1 = CR1_UE_TE_RE;
    init_serial();

    TEST_ASSERT_EQUAL_HEX32(0u, regs.CR1 & CR1_TXEIE);       // only RXNEIE came on
}

void test_tx_init_starts_with_an_empty_ring(void) {
    start();                                   // from 0xA5 garbage

    regs.DR = 0x77;
    regs.CR1 |= CR1_TXEIE;
    tx_interrupt();                            // spurious: nothing queued

    TEST_ASSERT_EQUAL_HEX32(0x77, regs.DR);    // nothing was sent
}

void test_tx_init_again_throws_away_queued_bytes(void) {
    start();
    put('A');
    put('B');

    init_serial();

    regs.DR = 0x77;
    tx_interrupt();
    TEST_ASSERT_EQUAL_HEX32(0x77, regs.DR);
}

/* ---------------------------------------------------------------- */
/* serial_write                                             */
/* ---------------------------------------------------------------- */

void test_write_async_on_empty_ring_returns_true(void) {
    start();
    TEST_ASSERT_TRUE(put('A'));
}

void test_write_async_sets_txeie_and_keeps_other_cr1_bits(void) {
    start();                                   // CR1 = 0x202C after rx_init
    TEST_ASSERT_EQUAL_HEX32(CR1_UE_TE_RE | CR1_RXNEIE, regs.CR1);

    put('A');

    TEST_ASSERT_EQUAL_HEX32(CR1_UE_TE_RE | CR1_RXNEIE | CR1_TXEIE, regs.CR1);
}

void test_write_async_never_writes_dr_itself(void) {
    start();
    regs.DR = 0x77;

    put('A');

    TEST_ASSERT_EQUAL_HEX32(0x77, regs.DR);
}

void test_write_async_second_byte_keeps_txeie_set(void) {
    start();
    put('A');
    put('B');

    TEST_ASSERT_EQUAL_HEX32(CR1_UE_TE_RE | CR1_RXNEIE | CR1_TXEIE, regs.CR1);
}

void test_write_async_accepts_exactly_the_ring_capacity(void) {
    start();

    for (uint32_t i = 0; i < TX_SIZE; i++) {
        TEST_ASSERT_TRUE_MESSAGE(put((uint8_t)i), "ring should still have room");
    }
    TEST_ASSERT_FALSE(put(0xEE));
}

void test_write_async_when_full_changes_nothing(void) {
    start();
    for (uint32_t i = 0; i < TX_SIZE; i++) {
        put((uint8_t)(i * 7u + 3u));
    }
    uint32_t cr1 = regs.CR1;

    TEST_ASSERT_FALSE(put(0xEE));

    TEST_ASSERT_EQUAL_HEX32(cr1, regs.CR1);

    // the rejected byte never shows up: only the TX_SIZE queued bytes come out, in order
    for (uint32_t i = 0; i < TX_SIZE; i++) {
        tx_interrupt();
        TEST_ASSERT_EQUAL_HEX8_MESSAGE((uint8_t)(i * 7u + 3u), regs.DR, "byte order");
    }
    TEST_ASSERT_EQUAL_HEX32(CR1_UE_TE_RE | CR1_RXNEIE, regs.CR1);   // done: TXEIE off
}

void test_write_async_has_room_again_after_one_byte_was_sent(void) {
    start();
    for (uint32_t i = 0; i < TX_SIZE; i++) {
        put(0x11);
    }
    tx_interrupt();                            // one byte leaves

    TEST_ASSERT_TRUE(put(0x22));
    TEST_ASSERT_FALSE(put(0x33));
}

/* ---------------------------------------------------------------- */
/* serial_irq: the TXE half                                    */
/* ---------------------------------------------------------------- */

void test_handler_txe_sends_the_oldest_byte(void) {
    start();
    put('A');
    put('B');

    tx_interrupt();

    TEST_ASSERT_EQUAL_HEX32('A', regs.DR);
}

void test_handler_txe_with_more_bytes_waiting_keeps_txeie(void) {
    start();
    put('A');
    put('B');

    tx_interrupt();

    TEST_ASSERT_EQUAL_HEX32(CR1_UE_TE_RE | CR1_RXNEIE | CR1_TXEIE, regs.CR1);
}

void test_handler_txe_sending_the_last_byte_clears_txeie(void) {
    start();
    put('A');

    tx_interrupt();

    TEST_ASSERT_EQUAL_HEX32('A', regs.DR);
    TEST_ASSERT_EQUAL_HEX32(CR1_UE_TE_RE | CR1_RXNEIE, regs.CR1);   // RXNEIE survives
}

void test_handler_txe_sends_bytes_in_order(void) {
    start();
    const char *msg = "hello\r\n";
    size_t n = strlen(msg);
    for (size_t i = 0; i < n; i++) {
        put((uint8_t)msg[i]);
    }

    char sent[16] = {0};
    for (size_t i = 0; i < n; i++) {
        tx_interrupt();
        sent[i] = (char)regs.DR;
    }

    TEST_ASSERT_EQUAL_STRING(msg, sent);
}

void test_handler_txe_ignored_when_txeie_is_off(void) {
    start();
    put('A');
    regs.CR1 &= ~CR1_TXEIE;                    // interrupt source switched off
    regs.DR = 0x77;

    tx_interrupt();

    TEST_ASSERT_EQUAL_HEX32(0x77, regs.DR);
    TEST_ASSERT_EQUAL_HEX32(CR1_UE_TE_RE | CR1_RXNEIE, regs.CR1);

    // and the byte is still queued
    regs.CR1 |= CR1_TXEIE;
    tx_interrupt();
    TEST_ASSERT_EQUAL_HEX32('A', regs.DR);
}

void test_handler_txeie_set_but_txe_clear_sends_nothing(void) {
    start();
    put('A');
    regs.DR = 0x77;
    uint32_t cr1 = regs.CR1;

    regs.SR = 0;
    serial_irq(&u);

    TEST_ASSERT_EQUAL_HEX32(0x77, regs.DR);
    TEST_ASSERT_EQUAL_HEX32(cr1, regs.CR1);
}

void test_handler_tc_alone_is_not_a_transmit_event(void) {
    start();
    put('A');
    regs.DR = 0x77;
    uint32_t cr1 = regs.CR1;

    regs.SR = SR_TC;
    serial_irq(&u);

    TEST_ASSERT_EQUAL_HEX32(0x77, regs.DR);
    TEST_ASSERT_EQUAL_HEX32(cr1, regs.CR1);
}

void test_handler_spurious_txe_with_empty_ring_clears_txeie_and_sends_nothing(void) {
    start();
    regs.CR1 |= CR1_TXEIE;                     // enabled although nothing is queued
    regs.DR = 0x77;

    tx_interrupt();

    TEST_ASSERT_EQUAL_HEX32(0x77, regs.DR);
    TEST_ASSERT_EQUAL_HEX32(CR1_UE_TE_RE | CR1_RXNEIE, regs.CR1);
}

void test_write_async_after_everything_was_sent_starts_again(void) {
    start();
    put('A');
    tx_interrupt();                            // sent, TXEIE off

    TEST_ASSERT_TRUE(put('B'));
    TEST_ASSERT_EQUAL_HEX32(CR1_UE_TE_RE | CR1_RXNEIE | CR1_TXEIE, regs.CR1);

    tx_interrupt();
    TEST_ASSERT_EQUAL_HEX32('B', regs.DR);
}

void test_handler_txe_is_served_even_when_rx_half_has_an_error(void) {
    start();
    put('A');

    regs.SR = SR_ORE | SR_TXE;                 // receive overrun AND transmit ready
    serial_irq(&u);

    TEST_ASSERT_EQUAL_UINT32(1, u.stats.overruns);
    TEST_ASSERT_EQUAL_HEX32('A', regs.DR);
    TEST_ASSERT_EQUAL_HEX32(CR1_UE_TE_RE | CR1_RXNEIE, regs.CR1);
}

void test_handler_transmit_does_not_disturb_received_bytes(void) {
    start();
    regs.SR = SR_RXNE;
    regs.DR = 0x42;
    serial_irq(&u);                      // one byte received

    put('A');
    tx_interrupt();

    uint8_t out = 0;
    TEST_ASSERT_TRUE((serial_read(&u, &out, 1u) == 1u));
    TEST_ASSERT_EQUAL_HEX8(0x42, out);
    TEST_ASSERT_EQUAL_HEX32('A', regs.DR);
}

int main(void) {
    UNITY_BEGIN();

    RUN_TEST(test_init_leaves_the_transmit_interrupt_off);
    RUN_TEST(test_tx_init_starts_with_an_empty_ring);
    RUN_TEST(test_tx_init_again_throws_away_queued_bytes);

    RUN_TEST(test_write_async_on_empty_ring_returns_true);
    RUN_TEST(test_write_async_sets_txeie_and_keeps_other_cr1_bits);
    RUN_TEST(test_write_async_never_writes_dr_itself);
    RUN_TEST(test_write_async_second_byte_keeps_txeie_set);
    RUN_TEST(test_write_async_accepts_exactly_the_ring_capacity);
    RUN_TEST(test_write_async_when_full_changes_nothing);
    RUN_TEST(test_write_async_has_room_again_after_one_byte_was_sent);

    RUN_TEST(test_handler_txe_sends_the_oldest_byte);
    RUN_TEST(test_handler_txe_with_more_bytes_waiting_keeps_txeie);
    RUN_TEST(test_handler_txe_sending_the_last_byte_clears_txeie);
    RUN_TEST(test_handler_txe_sends_bytes_in_order);
    RUN_TEST(test_handler_txe_ignored_when_txeie_is_off);
    RUN_TEST(test_handler_txeie_set_but_txe_clear_sends_nothing);
    RUN_TEST(test_handler_tc_alone_is_not_a_transmit_event);
    RUN_TEST(test_handler_spurious_txe_with_empty_ring_clears_txeie_and_sends_nothing);
    RUN_TEST(test_write_async_after_everything_was_sent_starts_again);
    RUN_TEST(test_handler_txe_is_served_even_when_rx_half_has_an_error);
    RUN_TEST(test_handler_transmit_does_not_disturb_received_bytes);


    return UNITY_END();
}
