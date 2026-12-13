//
// Tests for the DMA mode of serial: serial_init_dma, the receive buffer the stream fills, the
// transmit pieces the other stream sends, the interrupt handlers and the error counters.
//
// The real serial, uart_dma, uart, dma and ring_buffer run on fake registers (one USART, one DMA
// controller, two streams). The "hardware" is played by the helpers below:
//   dma_writes(n)   the receive stream writes n bytes into the buffer, moves NDTR, and raises HT
//                   or TC and runs the interrupt each time it passes a half of the buffer (what
//                   the chip does), unless the test says the interrupt is late (isr_runs)
//   finish_tx()     the transmit stream ends its transfer: EN clears, TC is set, the interrupt runs
// Three calls are wrapped: uart_dma_tx_start (to see which piece of the ring was handed to the
// stream, and to refuse), ring_buffer_peek (to play the writer at the very moment the transmit
// interrupt found the ring empty) and dma_remaining (to let the stream cross a half right after
// the position was sampled).
//
// What a host test cannot show: that the lap counting holds with real interrupt timing, that the
// dummy DR read really clears the flags, that the stream really reads DR. The Pi 5 loop test does.
//
// Expected values worked out from the reference manual (RM0390), not taken from the driver:
//   USART SR: PE 0x01, FE 0x02, NF 0x04, ORE 0x08, RXNE 0x20, TC 0x40
//   CR3: EIE 0x01, DMAR 0x40, DMAT 0x80
//   DMA1 HISR / HIFCR (streams 4..7), stream 5 starts at bit 6, stream 6 at bit 16:
//     stream 5: TEIF bit 9 (0x200), HTIF bit 10 (0x400), TCIF bit 11 (0x800)
//     stream 6: TEIF bit 19 (0x80000), HTIF bit 20 (0x100000), TCIF bit 21 (0x200000)

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "serial.h"

#define SR_PE   0x01u
#define SR_FE   0x02u
#define SR_NF   0x04u
#define SR_ORE  0x08u
#define SR_RXNE 0x20u
#define SR_TC   0x40u

#define CR3_DMA_RX 0x41u        // DMAR and EIE
#define CR3_DMAT   0x80u

#define RX_HT  0x400u
#define RX_TC  0x800u
#define RX_TE  0x200u
#define TX_HT  0x100000u
#define TX_TC  0x200000u
#define TX_TE  0x80000u

#define RX_SIZE 16u
#define HALF    8u
#define TX_SIZE 8u

static USART_TypeDef usart;
static DMA_TypeDef controller;
static DMA_Stream_TypeDef rx_stream;
static DMA_Stream_TypeDef tx_stream;

static Uart_t uart;
static Dma_t rx_dma;
static Dma_t tx_dma;
static Uart_Dma_t pair;
static Serial_t s;

static uint8_t rx_buf[RX_SIZE];
static uint8_t tx_buf[TX_SIZE];

// ---- the wrapped calls ----

static uint32_t tx_starts;
static const uint8_t *tx_run[8];
static uint16_t tx_len[8];
static bool tx_refuse;
static void (*after_empty_peek)(void);
static void (*after_head)(void);

Uart_Dma_Result_t __real_uart_dma_tx_start(Uart_Dma_t *, const uint8_t *, uint16_t);
uint32_t __real_ring_buffer_peek(const Ring_Buffer *, const uint8_t **);
uint16_t __real_dma_remaining(const Dma_t *);

uint16_t __wrap_dma_remaining(const Dma_t *dma) {
    const uint16_t head = __real_dma_remaining(dma);

    if (after_head != nullptr) {
        void (*hook)(void) = after_head;
        after_head = nullptr;
        hook();
    }

    return head;
}

Uart_Dma_Result_t __wrap_uart_dma_tx_start(Uart_Dma_t *dma, const uint8_t *data, const uint16_t len) {

    if (tx_starts < 8u) {
        tx_run[tx_starts] = data;
        tx_len[tx_starts] = len;
    }
    tx_starts++;

    if (tx_refuse) {
        return (Uart_Dma_Result_t){.status = UART_DMA_ERR_BUSY, .operation = UART_DMA_OP_TX_START};
    }

    return __real_uart_dma_tx_start(dma, data, len);
}

uint32_t __wrap_ring_buffer_peek(const Ring_Buffer *rb, const uint8_t **out) {
    const uint32_t len = __real_ring_buffer_peek(rb, out);

    if (len == 0u && after_empty_peek != nullptr) {
        void (*hook)(void) = after_empty_peek;
        after_empty_peek = nullptr;
        hook();
    }

    return len;
}

// ---- the fake hardware ----

static uint32_t total;              // bytes the receive stream has written in all
static bool isr_runs;

static void raise_rx(const uint32_t flags) {
    controller.HISR |= flags;
    serial_dma_rx_irq(&s);
    controller.HISR = 0u;
}

static void raise_tx(const uint32_t flags) {
    controller.HISR |= flags;
    serial_dma_tx_irq(&s);
    controller.HISR = 0u;
}

static void dma_writes(const uint32_t n) {

    for (uint32_t i = 0u; i < n; i++) {
        rx_buf[total & (RX_SIZE - 1u)] = (uint8_t)(total + 1u);
        total++;
        rx_stream.NDTR = RX_SIZE - (total & (RX_SIZE - 1u));       // reloads to the size at a lap

        if (total % HALF == 0u && isr_runs) {
            raise_rx(((total / HALF) & 1u) != 0u ? RX_HT : RX_TC);
        }
    }
}

static void finish_tx(void) {
    tx_stream.CR &= ~0x1u;
    raise_tx(TX_TC);
}

// the bytes read are the stream's bytes number first, first + 1, ...
static void expect_bytes(const uint8_t *got, const uint32_t first, const size_t n) {
    for (size_t i = 0u; i < n; i++) {
        TEST_ASSERT_EQUAL_UINT8_MESSAGE((uint8_t)(first + (uint32_t)i + 1u), got[i], "byte");
    }
}

static const uint8_t message[] = {10, 11, 12, 13, 14, 15, 16, 17, 18, 19};

void setUp(void) {
    memset(&usart, 0, sizeof usart);
    memset(&controller, 0, sizeof controller);
    memset(&rx_stream, 0, sizeof rx_stream);
    memset(&tx_stream, 0, sizeof tx_stream);
    memset(rx_buf, 0, sizeof rx_buf);
    memset(tx_buf, 0, sizeof tx_buf);
    memset(&s, 0xA5, sizeof s);
    uart = (Uart_t){.regs = &usart};

    total = 0u;
    isr_runs = true;
    tx_starts = 0u;
    tx_refuse = false;
    after_empty_peek = nullptr;
    after_head = nullptr;
    memset(tx_run, 0, sizeof tx_run);
    memset(tx_len, 0, sizeof tx_len);

    const Dma_Config rx = {.channel = 4u, .direction = DMA_DIR_PERIPHERAL_TO_MEMORY, .circular = true,
                           .priority = DMA_PRIORITY_HIGH,
                           .irq = DMA_IRQ_HALF_TRANSFER | DMA_IRQ_TRANSFER_COMPLETE};
    const Dma_Config tx = {.channel = 4u, .direction = DMA_DIR_MEMORY_TO_PERIPHERAL, .circular = false,
                           .priority = DMA_PRIORITY_MEDIUM, .irq = 0u};
    TEST_ASSERT_EQUAL(DMA_OK, dma_init(&rx_dma, &controller, &rx_stream, 5u, &rx).status);
    TEST_ASSERT_EQUAL(DMA_OK, dma_init(&tx_dma, &controller, &tx_stream, 6u, &tx).status);
    TEST_ASSERT_EQUAL(UART_DMA_OK, uart_dma_init(&pair, &uart, &rx_dma, &tx_dma).status);
    TEST_ASSERT_EQUAL(SERIAL_OK, serial_init_dma(&s, &pair, rx_buf, RX_SIZE, tx_buf, TX_SIZE).status);

    // starting a stream clears its stale flags: what the tests read here is what they caused
    controller.LIFCR = 0u;
    controller.HIFCR = 0u;
}

void tearDown(void) {}

/* ---- serial_init_dma -------------------------------------------------- */

void test_init_dma_starts_the_receive_stream_on_the_whole_buffer(void) {
    TEST_ASSERT_EQUAL(SERIAL_MODE_DMA, s.mode);
    TEST_ASSERT_EQUAL_PTR(&uart, s.uart);
    TEST_ASSERT_TRUE(dma_is_running(&rx_dma));
    TEST_ASSERT_EQUAL_UINT32(RX_SIZE, rx_stream.NDTR);
    TEST_ASSERT_EQUAL_HEX32(CR3_DMA_RX, usart.CR3);
}

void test_init_dma_leaves_the_transmit_stream_idle_and_the_counters_at_zero(void) {
    const Serial_Stats_t stats = serial_stats(&s);

    TEST_ASSERT_FALSE(dma_is_running(&tx_dma));
    TEST_ASSERT_EQUAL_UINT32(0u, stats.dropped + stats.overruns + stats.framing + stats.noise
                                 + stats.parity + stats.dma_errors);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)ring_buffer_count(&s.tx));
}

void test_init_dma_with_null_arguments_fails_with_null(void) {
    Serial_t other;

    TEST_ASSERT_EQUAL(SERIAL_ERR_NULL, serial_init_dma(nullptr, &pair, rx_buf, RX_SIZE, tx_buf, TX_SIZE).status);
    TEST_ASSERT_EQUAL(SERIAL_ERR_NULL, serial_init_dma(&other, nullptr, rx_buf, RX_SIZE, tx_buf, TX_SIZE).status);
    TEST_ASSERT_EQUAL(SERIAL_ERR_NULL, serial_init_dma(&other, &pair, nullptr, RX_SIZE, tx_buf, TX_SIZE).status);
    TEST_ASSERT_EQUAL(SERIAL_ERR_NULL, serial_init_dma(&other, &pair, rx_buf, RX_SIZE, nullptr, TX_SIZE).status);
}

void test_init_dma_without_both_streams_fails_with_dma(void) {
    Serial_t other;
    Uart_Dma_t rx_only = {0};
    Uart_Dma_t tx_only = {0};
    TEST_ASSERT_EQUAL(UART_DMA_OK, uart_dma_init(&rx_only, &uart, &rx_dma, nullptr).status);
    TEST_ASSERT_EQUAL(UART_DMA_OK, uart_dma_init(&tx_only, &uart, nullptr, &tx_dma).status);

    const Serial_Result_t result = serial_init_dma(&other, &rx_only, rx_buf, RX_SIZE, tx_buf, TX_SIZE);

    TEST_ASSERT_EQUAL(SERIAL_ERR_DMA, result.status);
    TEST_ASSERT_EQUAL(SERIAL_OP_INIT, result.operation);
    TEST_ASSERT_NOT_EQUAL_UINT32(0u, result.line);
    TEST_ASSERT_EQUAL(SERIAL_ERR_DMA, serial_init_dma(&other, &tx_only, rx_buf, RX_SIZE, tx_buf, TX_SIZE).status);
}

void test_init_dma_rejects_ring_sizes_the_stream_cannot_use(void) {
    Serial_t other;
    static uint8_t big[65536u];
    const uint32_t bad_sizes[] = {0u, 1u, 3u, 12u, 65536u};

    for (size_t i = 0u; i < sizeof bad_sizes / sizeof bad_sizes[0]; i++) {
        TEST_ASSERT_EQUAL(SERIAL_ERR_STORAGE, serial_init_dma(&other, &pair, big, bad_sizes[i], tx_buf, TX_SIZE).status);
        TEST_ASSERT_EQUAL(SERIAL_ERR_STORAGE, serial_init_dma(&other, &pair, rx_buf, RX_SIZE, big, bad_sizes[i]).status);
    }
}

void test_init_dma_accepts_the_smallest_and_the_largest_ring(void) {
    Serial_t other;
    static uint8_t big[32768u];
    Dma_t rx;
    Dma_t tx;
    Uart_Dma_t fresh;
    const Dma_Config rxc = {.channel = 4u, .direction = DMA_DIR_PERIPHERAL_TO_MEMORY, .circular = true,
                            .irq = DMA_IRQ_HALF_TRANSFER | DMA_IRQ_TRANSFER_COMPLETE};
    const Dma_Config txc = {.channel = 4u, .direction = DMA_DIR_MEMORY_TO_PERIPHERAL};
    DMA_Stream_TypeDef rs = {0};
    DMA_Stream_TypeDef ts = {0};
    TEST_ASSERT_EQUAL(DMA_OK, dma_init(&rx, &controller, &rs, 5u, &rxc).status);
    TEST_ASSERT_EQUAL(DMA_OK, dma_init(&tx, &controller, &ts, 6u, &txc).status);
    TEST_ASSERT_EQUAL(UART_DMA_OK, uart_dma_init(&fresh, &uart, &rx, &tx).status);

    TEST_ASSERT_EQUAL(SERIAL_OK, serial_init_dma(&other, &fresh, big, 32768u, big, 2u).status);
    TEST_ASSERT_EQUAL_UINT32(32768u, rs.NDTR);
}

void test_init_dma_with_a_receive_stream_that_does_not_raise_the_half_interrupts_fails_with_dma_and_what_is_missing(void) {
    Serial_t other;
    Dma_t rx;
    Dma_t tx;
    Uart_Dma_t fresh;
    const Dma_Config rxc = {.channel = 4u, .direction = DMA_DIR_PERIPHERAL_TO_MEMORY, .circular = true};   // no irq
    const Dma_Config txc = {.channel = 4u, .direction = DMA_DIR_MEMORY_TO_PERIPHERAL};
    DMA_Stream_TypeDef rs = {0};
    DMA_Stream_TypeDef ts = {0};
    TEST_ASSERT_EQUAL(DMA_OK, dma_init(&rx, &controller, &rs, 5u, &rxc).status);
    TEST_ASSERT_EQUAL(DMA_OK, dma_init(&tx, &controller, &ts, 6u, &txc).status);
    TEST_ASSERT_EQUAL(UART_DMA_OK, uart_dma_init(&fresh, &uart, &rx, &tx).status);

    const Serial_Result_t result = serial_init_dma(&other, &fresh, rx_buf, RX_SIZE, tx_buf, TX_SIZE);

    TEST_ASSERT_EQUAL(SERIAL_ERR_DMA, result.status);
    TEST_ASSERT_EQUAL_UINT32(DMA_RING_BAD_NO_HALF_IRQ | DMA_RING_BAD_NO_FULL_IRQ, result.code);
    TEST_ASSERT_EQUAL_UINT32(0u, rs.NDTR);                  // and the stream was not started
    TEST_ASSERT_BITS(0x1u, 0x0u, rs.CR);
}

void test_init_dma_when_the_stream_will_not_start_fails_with_dma_and_its_status(void) {
    Serial_t other;
    rx_stream.CR |= 0x1u;                   // the stream is running already

    const Serial_Result_t result = serial_init_dma(&other, &pair, rx_buf, RX_SIZE, tx_buf, TX_SIZE);

    TEST_ASSERT_EQUAL(SERIAL_ERR_DMA, result.status);
    TEST_ASSERT_EQUAL_UINT32(UART_DMA_ERR_BUSY, result.code);
}

/* ---- serial_read: the stream's buffer is the ring --------------------- */

void test_read_with_nothing_received_returns_zero(void) {
    uint8_t out[4];

    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)serial_read(&s, out, sizeof out));
}

void test_read_returns_the_bytes_the_stream_wrote_in_order(void) {
    uint8_t out[16] = {0};
    dma_writes(5u);

    TEST_ASSERT_EQUAL_UINT32(5u, (uint32_t)serial_read(&s, out, sizeof out));
    expect_bytes(out, 0u, 5u);
}

void test_read_takes_at_most_len_and_the_rest_stays_for_the_next_call(void) {
    uint8_t out[16] = {0};
    dma_writes(6u);

    TEST_ASSERT_EQUAL_UINT32(2u, (uint32_t)serial_read(&s, out, 2u));
    expect_bytes(out, 0u, 2u);
    TEST_ASSERT_EQUAL_UINT32(4u, (uint32_t)serial_read(&s, out, sizeof out));
    expect_bytes(out, 2u, 4u);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)serial_read(&s, out, sizeof out));
}

void test_read_does_not_return_a_byte_twice(void) {
    uint8_t out[16];
    dma_writes(3u);
    TEST_ASSERT_EQUAL_UINT32(3u, (uint32_t)serial_read(&s, out, sizeof out));

    dma_writes(2u);

    TEST_ASSERT_EQUAL_UINT32(2u, (uint32_t)serial_read(&s, out, sizeof out));
    expect_bytes(out, 3u, 2u);
}

void test_read_follows_the_stream_across_the_end_of_the_buffer(void) {
    uint8_t out[16] = {0};
    dma_writes(12u);
    TEST_ASSERT_EQUAL_UINT32(12u, (uint32_t)serial_read(&s, out, sizeof out));

    dma_writes(8u);                                 // slots 12..15, then 0..3

    TEST_ASSERT_EQUAL_UINT32(8u, (uint32_t)serial_read(&s, out, sizeof out));
    expect_bytes(out, 12u, 8u);
}

void test_read_of_a_buffer_that_is_exactly_full_returns_all_of_it(void) {
    uint8_t out[32] = {0};
    dma_writes(RX_SIZE);            // a whole lap, nothing read: position is back at 0

    TEST_ASSERT_EQUAL_UINT32(RX_SIZE, (uint32_t)serial_read(&s, out, sizeof out));
    expect_bytes(out, 0u, RX_SIZE);
    TEST_ASSERT_EQUAL_UINT32(0u, serial_stats(&s).dropped);
}

void test_read_after_many_laps_with_a_reader_that_keeps_up_never_loses_a_byte(void) {
    uint8_t out[16];
    uint32_t read_in_all = 0u;

    for (uint32_t round = 0u; round < 40u; round++) {
        dma_writes(7u);
        const size_t n = serial_read(&s, out, sizeof out);
        TEST_ASSERT_EQUAL_UINT32(7u, (uint32_t)n);
        expect_bytes(out, read_in_all, n);
        read_in_all += (uint32_t)n;
    }

    TEST_ASSERT_EQUAL_UINT32(0u, serial_stats(&s).dropped);
}

void test_read_of_a_reader_that_fell_behind_gets_the_newest_bytes_and_counts_the_lost_ones(void) {
    uint8_t out[32] = {0};
    dma_writes(20u);                // 4 more than the buffer holds: bytes 0..3 are gone

    TEST_ASSERT_EQUAL_UINT32(RX_SIZE, (uint32_t)serial_read(&s, out, sizeof out));

    expect_bytes(out, 4u, RX_SIZE);
    TEST_ASSERT_EQUAL_UINT32(4u, serial_stats(&s).dropped);
}

void test_read_of_a_reader_many_laps_behind_counts_everything_it_missed(void) {
    uint8_t out[32] = {0};
    dma_writes(53u);

    TEST_ASSERT_EQUAL_UINT32(RX_SIZE, (uint32_t)serial_read(&s, out, sizeof out));

    expect_bytes(out, 37u, RX_SIZE);
    TEST_ASSERT_EQUAL_UINT32(53u - RX_SIZE, serial_stats(&s).dropped);
}

void test_read_counts_the_lost_bytes_once_and_goes_on_normally_after(void) {
    uint8_t out[32] = {0};
    dma_writes(20u);
    TEST_ASSERT_EQUAL_UINT32(RX_SIZE, (uint32_t)serial_read(&s, out, sizeof out));

    dma_writes(3u);

    TEST_ASSERT_EQUAL_UINT32(3u, (uint32_t)serial_read(&s, out, sizeof out));
    expect_bytes(out, 20u, 3u);
    TEST_ASSERT_EQUAL_UINT32(4u, serial_stats(&s).dropped);
}

void test_read_is_right_while_the_interrupt_is_late_past_a_half(void) {
    uint8_t out[32] = {0};
    isr_runs = false;
    dma_writes(12u);                // crossed the first half, the interrupt has not run yet

    TEST_ASSERT_EQUAL_UINT32(12u, (uint32_t)serial_read(&s, out, sizeof out));

    expect_bytes(out, 0u, 12u);
}

void test_read_is_right_when_the_late_interrupt_arrives_in_between(void) {
    uint8_t out[32] = {0};
    isr_runs = false;
    dma_writes(12u);
    TEST_ASSERT_EQUAL_UINT32(12u, (uint32_t)serial_read(&s, out, sizeof out));

    raise_rx(RX_HT);                // the half that was crossed, reported late
    dma_writes(2u);

    TEST_ASSERT_EQUAL_UINT32(2u, (uint32_t)serial_read(&s, out, sizeof out));
    expect_bytes(out, 12u, 2u);
}

static void stream_writes_the_byte_that_crosses_the_half(void) {
    dma_writes(1u);                 // the 8th byte: HT is raised and its interrupt runs, floor 0 -> 8
}

void test_read_is_right_when_the_stream_crosses_a_half_between_the_two_reads(void) {
    uint8_t out[32] = {0};
    isr_runs = false;
    dma_writes(7u);
    isr_runs = true;
    after_head = stream_writes_the_byte_that_crosses_the_half;

    // the position was sampled at 7, then the stream wrote byte 8 and the interrupt moved the floor.
    // The read goes round again and takes the 8th as well; read in the wrong order the first look
    // would have counted 8 + 15 bytes, an overrun
    TEST_ASSERT_EQUAL_UINT32(8u, (uint32_t)serial_read(&s, out, sizeof out));

    expect_bytes(out, 0u, 8u);
    TEST_ASSERT_EQUAL_UINT32(0u, serial_stats(&s).dropped);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)serial_read(&s, out, sizeof out));
}

void test_read_is_right_when_the_byte_counters_pass_2_to_the_32(void) {
    uint8_t out[32] = {0};
    total = 0xFFFFFFF8u;            // slot 8 of the buffer, in the second half
    rx_stream.NDTR = 8u;
    atomic_store(&s.dma.rx_ring.floor, 0xFFFFFFF8u);
    s.dma.rx_ring.consumed = 0xFFFFFFF8u;

    dma_writes(12u);                // crosses the end of the lap and the wrap of the counter

    TEST_ASSERT_EQUAL_UINT32(12u, (uint32_t)serial_read(&s, out, sizeof out));
    expect_bytes(out, 0xFFFFFFF8u, 12u);
    TEST_ASSERT_EQUAL_UINT32(0u, serial_stats(&s).dropped);
}

void test_read_with_null_arguments_returns_zero(void) {
    uint8_t out[4];
    dma_writes(2u);

    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)serial_read(nullptr, out, sizeof out));
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)serial_read(&s, nullptr, sizeof out));
}

/* ---- the receive stream's interrupt ----------------------------------- */

void test_rx_irq_on_half_transfer_adds_half_a_buffer_and_clears_the_flag(void) {
    controller.HISR = RX_HT;
    serial_dma_rx_irq(&s);

    TEST_ASSERT_EQUAL_UINT32(HALF, atomic_load(&s.dma.rx_ring.floor));
    TEST_ASSERT_EQUAL_HEX32(RX_HT, controller.HIFCR);
}

void test_rx_irq_on_transfer_complete_adds_half_a_buffer_and_clears_the_flag(void) {
    controller.HISR = RX_TC;
    serial_dma_rx_irq(&s);

    TEST_ASSERT_EQUAL_UINT32(HALF, atomic_load(&s.dma.rx_ring.floor));
    TEST_ASSERT_EQUAL_HEX32(RX_TC, controller.HIFCR);
}

void test_rx_irq_with_both_flags_set_adds_a_whole_buffer(void) {
    controller.HISR = RX_HT | RX_TC;
    serial_dma_rx_irq(&s);

    TEST_ASSERT_EQUAL_UINT32(RX_SIZE, atomic_load(&s.dma.rx_ring.floor));
}

void test_rx_irq_with_no_flag_changes_nothing(void) {
    controller.HISR = TX_TC;        // the other stream's flag is not ours
    serial_dma_rx_irq(&s);

    TEST_ASSERT_EQUAL_UINT32(0u, atomic_load(&s.dma.rx_ring.floor));
    TEST_ASSERT_EQUAL_HEX32(0u, controller.HIFCR);
}

void test_rx_irq_counts_a_transfer_error(void) {
    controller.HISR = RX_TE;
    serial_dma_rx_irq(&s);

    TEST_ASSERT_EQUAL_UINT32(1u, serial_stats(&s).dma_errors);
    TEST_ASSERT_EQUAL_HEX32(RX_TE, controller.HIFCR);
}

void test_the_stream_irqs_ignore_a_serial_in_interrupt_mode(void) {
    uint8_t rx_ring[8];
    uint8_t tx_ring[8];
    Serial_t lean;
    TEST_ASSERT_EQUAL(SERIAL_OK, serial_init(&lean, &uart, rx_ring, 8u, tx_ring, 8u).status);
    controller.HISR = RX_HT | TX_TC;

    serial_dma_rx_irq(&lean);
    serial_dma_tx_irq(&lean);

    TEST_ASSERT_EQUAL_HEX32(0u, controller.HIFCR);
}

/* ---- the usart interrupt in dma mode: errors only ---------------------- */

void test_usart_irq_counts_each_error_flag_once(void) {
    usart.SR = SR_ORE;
    serial_irq(&s);
    usart.SR = SR_FE;
    serial_irq(&s);
    usart.SR = SR_NF;
    serial_irq(&s);
    usart.SR = SR_PE;
    serial_irq(&s);

    const Serial_Stats_t stats = serial_stats(&s);
    TEST_ASSERT_EQUAL_UINT32(1u, stats.overruns);
    TEST_ASSERT_EQUAL_UINT32(1u, stats.framing);
    TEST_ASSERT_EQUAL_UINT32(1u, stats.noise);
    TEST_ASSERT_EQUAL_UINT32(1u, stats.parity);
}

void test_usart_irq_counts_several_errors_in_one_go(void) {
    usart.SR = SR_ORE | SR_FE | SR_NF;
    serial_irq(&s);

    const Serial_Stats_t stats = serial_stats(&s);
    TEST_ASSERT_EQUAL_UINT32(1u, stats.overruns);
    TEST_ASSERT_EQUAL_UINT32(1u, stats.framing);
    TEST_ASSERT_EQUAL_UINT32(1u, stats.noise);
    TEST_ASSERT_EQUAL_UINT32(0u, stats.parity);
}

void test_usart_irq_without_an_error_counts_nothing_and_takes_no_byte(void) {
    usart.SR = SR_RXNE | SR_TC;
    usart.DR = 0x5Au;
    serial_irq(&s);

    const Serial_Stats_t stats = serial_stats(&s);
    TEST_ASSERT_EQUAL_UINT32(0u, stats.overruns + stats.framing + stats.noise + stats.parity);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)ring_buffer_count(&s.rx));
}

void test_usart_irq_does_not_put_a_byte_with_an_error_in_any_ring(void) {
    usart.SR = SR_RXNE | SR_FE;
    usart.DR = 0x5Au;
    serial_irq(&s);

    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)ring_buffer_count(&s.rx));      // the stream moves bytes, not this
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)ring_buffer_count(&s.tx));
}

/* ---- serial_write: contiguous pieces of the transmit ring --------------- */

void test_write_starts_the_transmit_stream_on_what_was_queued(void) {
    TEST_ASSERT_EQUAL_UINT32(4u, (uint32_t)serial_write(&s, message, 4u));

    TEST_ASSERT_EQUAL_UINT32(1u, tx_starts);
    TEST_ASSERT_EQUAL_PTR(&tx_buf[0], tx_run[0]);
    TEST_ASSERT_EQUAL_UINT16(4u, tx_len[0]);
    TEST_ASSERT_TRUE(dma_is_running(&tx_dma));
    TEST_ASSERT_EQUAL_UINT32(4u, tx_stream.NDTR);
    TEST_ASSERT_EQUAL_HEX32(CR3_DMA_RX | CR3_DMAT, usart.CR3);
    TEST_ASSERT_EQUAL_UINT8(10u, tx_buf[0]);
    TEST_ASSERT_EQUAL_UINT8(13u, tx_buf[3]);
}

void test_write_of_nothing_starts_nothing(void) {
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)serial_write(&s, message, 0u));

    TEST_ASSERT_EQUAL_UINT32(0u, tx_starts);
}

void test_write_while_a_transfer_runs_only_queues(void) {
    (void)serial_write(&s, message, 3u);

    TEST_ASSERT_EQUAL_UINT32(2u, (uint32_t)serial_write(&s, &message[3], 2u));

    TEST_ASSERT_EQUAL_UINT32(1u, tx_starts);
    TEST_ASSERT_EQUAL_UINT32(5u, (uint32_t)ring_buffer_count(&s.tx));
    TEST_ASSERT_EQUAL_UINT32(3u, tx_stream.NDTR);           // the running piece is untouched
}

void test_write_returns_what_fitted_and_the_piece_in_flight_still_takes_room(void) {
    TEST_ASSERT_EQUAL_UINT32(TX_SIZE, (uint32_t)serial_write(&s, message, 10u));
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)serial_write(&s, message, 2u));

    TEST_ASSERT_EQUAL_UINT32(1u, tx_starts);
}

void test_the_end_of_a_transfer_frees_its_bytes_and_a_later_write_starts_again(void) {
    (void)serial_write(&s, message, 4u);

    finish_tx();

    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)ring_buffer_count(&s.tx));
    TEST_ASSERT_EQUAL_UINT32(1u, tx_starts);                // nothing left, nothing started
    TEST_ASSERT_EQUAL_HEX32(TX_TC, controller.HIFCR);

    TEST_ASSERT_EQUAL_UINT32(2u, (uint32_t)serial_write(&s, message, 2u));
    TEST_ASSERT_EQUAL_UINT32(2u, tx_starts);
    TEST_ASSERT_EQUAL_PTR(&tx_buf[4], tx_run[1]);           // the ring goes on where it stopped
}

void test_the_end_of_a_transfer_starts_what_was_queued_meanwhile(void) {
    (void)serial_write(&s, message, 3u);
    (void)serial_write(&s, &message[3], 2u);

    finish_tx();

    TEST_ASSERT_EQUAL_UINT32(2u, tx_starts);
    TEST_ASSERT_EQUAL_PTR(&tx_buf[3], tx_run[1]);
    TEST_ASSERT_EQUAL_UINT16(2u, tx_len[1]);
    TEST_ASSERT_EQUAL_UINT32(2u, tx_stream.NDTR);
    TEST_ASSERT_EQUAL_UINT32(2u, (uint32_t)ring_buffer_count(&s.tx));
}

void test_a_ring_that_wraps_goes_out_as_two_pieces(void) {
    (void)serial_write(&s, message, 6u);
    finish_tx();                                            // slots 0..5 sent, tail at 6

    TEST_ASSERT_EQUAL_UINT32(5u, (uint32_t)serial_write(&s, message, 5u));      // slots 6, 7, 0, 1, 2

    TEST_ASSERT_EQUAL_UINT32(2u, tx_starts);
    TEST_ASSERT_EQUAL_PTR(&tx_buf[6], tx_run[1]);
    TEST_ASSERT_EQUAL_UINT16(2u, tx_len[1]);                // up to the end of the storage only

    finish_tx();

    TEST_ASSERT_EQUAL_UINT32(3u, tx_starts);
    TEST_ASSERT_EQUAL_PTR(&tx_buf[0], tx_run[2]);
    TEST_ASSERT_EQUAL_UINT16(3u, tx_len[2]);

    finish_tx();

    TEST_ASSERT_EQUAL_UINT32(3u, tx_starts);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)ring_buffer_count(&s.tx));
}

void test_a_transfer_error_counts_and_still_frees_the_piece(void) {
    (void)serial_write(&s, message, 4u);
    tx_stream.CR &= ~0x1u;

    raise_tx(TX_TE);

    TEST_ASSERT_EQUAL_UINT32(1u, serial_stats(&s).dma_errors);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)ring_buffer_count(&s.tx));
    TEST_ASSERT_EQUAL_HEX32(TX_TE, controller.HIFCR);
}

void test_a_transmit_interrupt_that_is_not_the_end_of_a_transfer_changes_nothing(void) {
    (void)serial_write(&s, message, 4u);

    raise_tx(TX_HT);

    TEST_ASSERT_EQUAL_UINT32(4u, (uint32_t)ring_buffer_count(&s.tx));
    TEST_ASSERT_EQUAL_UINT32(1u, tx_starts);
}

// serial_write running at the very moment the transmit interrupt has looked at the ring and found it
// empty: it queues its byte, sees a transfer still marked as running, and leaves it to the interrupt
static void write_a_late_byte(void) {
    static const uint8_t late[] = {99};

    (void)serial_write(&s, late, 1u);
}

void test_a_write_that_lands_just_as_the_interrupt_finds_the_ring_empty_is_not_stranded(void) {
    (void)serial_write(&s, message, 4u);
    tx_stream.CR &= ~0x1u;
    after_empty_peek = write_a_late_byte;

    raise_tx(TX_TC);

    TEST_ASSERT_EQUAL_UINT32(2u, tx_starts);
    TEST_ASSERT_EQUAL_UINT16(1u, tx_len[1]);
    TEST_ASSERT_EQUAL_UINT8(99u, *tx_run[1]);
}

void test_a_start_the_stream_refuses_counts_an_error_and_keeps_the_bytes_for_the_next_write(void) {
    tx_refuse = true;

    TEST_ASSERT_EQUAL_UINT32(3u, (uint32_t)serial_write(&s, message, 3u));

    TEST_ASSERT_EQUAL_UINT32(1u, serial_stats(&s).dma_errors);
    TEST_ASSERT_EQUAL_UINT32(3u, (uint32_t)ring_buffer_count(&s.tx));

    tx_refuse = false;
    TEST_ASSERT_EQUAL_UINT32(1u, (uint32_t)serial_write(&s, &message[3], 1u));

    TEST_ASSERT_EQUAL_UINT32(2u, tx_starts);
    TEST_ASSERT_EQUAL_UINT16(4u, tx_len[1]);                // all four, the refused three included
}

void test_write_with_null_arguments_returns_zero(void) {
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)serial_write(nullptr, message, 2u));
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)serial_write(&s, nullptr, 2u));
    TEST_ASSERT_EQUAL_UINT32(0u, tx_starts);
}

/* ---- serial_flush ------------------------------------------------------- */

void test_flush_with_nothing_queued_waits_only_for_the_shift_register(void) {
    usart.SR = SR_TC;

    TEST_ASSERT_EQUAL(SERIAL_OK, serial_flush(&s, 10u).status);
}

void test_flush_times_out_while_a_transfer_has_not_ended(void) {
    usart.SR = SR_TC;
    (void)serial_write(&s, message, 4u);

    const Serial_Result_t result = serial_flush(&s, 10u);

    TEST_ASSERT_EQUAL(SERIAL_ERR_TIMEOUT, result.status);
    TEST_ASSERT_EQUAL(SERIAL_OP_FLUSH, result.operation);
}

void test_flush_is_done_once_the_last_transfer_ended_and_the_uart_is_idle(void) {
    usart.SR = SR_TC;
    (void)serial_write(&s, message, 4u);
    finish_tx();

    TEST_ASSERT_EQUAL(SERIAL_OK, serial_flush(&s, 10u).status);
}

void test_flush_times_out_when_the_last_byte_is_still_in_the_shift_register(void) {
    usart.SR = 0u;
    (void)serial_write(&s, message, 4u);
    finish_tx();

    TEST_ASSERT_EQUAL(SERIAL_ERR_TIMEOUT, serial_flush(&s, 10u).status);
}

/* ---- the snapshot -------------------------------------------------------- */

void test_stats_include_the_dma_error_count(void) {
    controller.HISR = RX_TE;
    serial_dma_rx_irq(&s);
    controller.HISR = 0u;
    controller.HISR = TX_TE;
    serial_dma_tx_irq(&s);

    TEST_ASSERT_EQUAL_UINT32(2u, serial_stats(&s).dma_errors);
}

static void run_init_and_read_tests(void) {
    RUN_TEST(test_init_dma_starts_the_receive_stream_on_the_whole_buffer);
    RUN_TEST(test_init_dma_leaves_the_transmit_stream_idle_and_the_counters_at_zero);
    RUN_TEST(test_init_dma_with_null_arguments_fails_with_null);
    RUN_TEST(test_init_dma_without_both_streams_fails_with_dma);
    RUN_TEST(test_init_dma_rejects_ring_sizes_the_stream_cannot_use);
    RUN_TEST(test_init_dma_accepts_the_smallest_and_the_largest_ring);
    RUN_TEST(test_init_dma_with_a_receive_stream_that_does_not_raise_the_half_interrupts_fails_with_dma_and_what_is_missing);
    RUN_TEST(test_init_dma_when_the_stream_will_not_start_fails_with_dma_and_its_status);

    RUN_TEST(test_read_with_nothing_received_returns_zero);
    RUN_TEST(test_read_returns_the_bytes_the_stream_wrote_in_order);
    RUN_TEST(test_read_takes_at_most_len_and_the_rest_stays_for_the_next_call);
    RUN_TEST(test_read_does_not_return_a_byte_twice);
    RUN_TEST(test_read_follows_the_stream_across_the_end_of_the_buffer);
    RUN_TEST(test_read_of_a_buffer_that_is_exactly_full_returns_all_of_it);
    RUN_TEST(test_read_after_many_laps_with_a_reader_that_keeps_up_never_loses_a_byte);
    RUN_TEST(test_read_of_a_reader_that_fell_behind_gets_the_newest_bytes_and_counts_the_lost_ones);
    RUN_TEST(test_read_of_a_reader_many_laps_behind_counts_everything_it_missed);
    RUN_TEST(test_read_counts_the_lost_bytes_once_and_goes_on_normally_after);
    RUN_TEST(test_read_is_right_while_the_interrupt_is_late_past_a_half);
    RUN_TEST(test_read_is_right_when_the_late_interrupt_arrives_in_between);
    RUN_TEST(test_read_is_right_when_the_stream_crosses_a_half_between_the_two_reads);
    RUN_TEST(test_read_is_right_when_the_byte_counters_pass_2_to_the_32);
    RUN_TEST(test_read_with_null_arguments_returns_zero);
}

static void run_interrupt_tests(void) {
    RUN_TEST(test_rx_irq_on_half_transfer_adds_half_a_buffer_and_clears_the_flag);
    RUN_TEST(test_rx_irq_on_transfer_complete_adds_half_a_buffer_and_clears_the_flag);
    RUN_TEST(test_rx_irq_with_both_flags_set_adds_a_whole_buffer);
    RUN_TEST(test_rx_irq_with_no_flag_changes_nothing);
    RUN_TEST(test_rx_irq_counts_a_transfer_error);
    RUN_TEST(test_the_stream_irqs_ignore_a_serial_in_interrupt_mode);

    RUN_TEST(test_usart_irq_counts_each_error_flag_once);
    RUN_TEST(test_usart_irq_counts_several_errors_in_one_go);
    RUN_TEST(test_usart_irq_without_an_error_counts_nothing_and_takes_no_byte);
    RUN_TEST(test_usart_irq_does_not_put_a_byte_with_an_error_in_any_ring);
}

static void run_transmit_tests(void) {
    RUN_TEST(test_write_starts_the_transmit_stream_on_what_was_queued);
    RUN_TEST(test_write_of_nothing_starts_nothing);
    RUN_TEST(test_write_while_a_transfer_runs_only_queues);
    RUN_TEST(test_write_returns_what_fitted_and_the_piece_in_flight_still_takes_room);
    RUN_TEST(test_the_end_of_a_transfer_frees_its_bytes_and_a_later_write_starts_again);
    RUN_TEST(test_the_end_of_a_transfer_starts_what_was_queued_meanwhile);
    RUN_TEST(test_a_ring_that_wraps_goes_out_as_two_pieces);
    RUN_TEST(test_a_transfer_error_counts_and_still_frees_the_piece);
    RUN_TEST(test_a_transmit_interrupt_that_is_not_the_end_of_a_transfer_changes_nothing);
    RUN_TEST(test_a_write_that_lands_just_as_the_interrupt_finds_the_ring_empty_is_not_stranded);
    RUN_TEST(test_a_start_the_stream_refuses_counts_an_error_and_keeps_the_bytes_for_the_next_write);
    RUN_TEST(test_write_with_null_arguments_returns_zero);

    RUN_TEST(test_flush_with_nothing_queued_waits_only_for_the_shift_register);
    RUN_TEST(test_flush_times_out_while_a_transfer_has_not_ended);
    RUN_TEST(test_flush_is_done_once_the_last_transfer_ended_and_the_uart_is_idle);
    RUN_TEST(test_flush_times_out_when_the_last_byte_is_still_in_the_shift_register);

    RUN_TEST(test_stats_include_the_dma_error_count);
}

int main(void) {
    UNITY_BEGIN();

    run_init_and_read_tests();
    run_interrupt_tests();
    run_transmit_tests();

    return UNITY_END();
}
