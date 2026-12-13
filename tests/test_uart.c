//
// Tests for the register-level uart driver: uart_calc_brr, uart_init, the sync read and write,
// and the accessors an interrupt service routine builds on (flags, data, interrupt enables)
//
// Test naming convention:  test_<function>_<situation>_<what must be true>
//
// With 16x oversampling the USART baud rate register holds the divider as a
// 12.4 fixed-point number (12 bits mantissa, 4 bits fraction), and that is
// numerically just  BRR = fck / baud  rounded to the nearest integer.
// Every expected value below was worked out by hand from that formula and is
// written as a literal on purpose: it is independent of the code under test.
//
// Rules these tests define:
//  - round to nearest, a tie (.5) rounds up
//  - 0 is returned when the value cannot be programmed:
//      baud == 0, divider < 16 (mantissa 0), divider > 0xFFFF (16 bits)
//  - large clocks must not overflow the intermediate sum

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "unity.h"
#include "uart.h"

// Register bits written as literals, worked out from the reference manual:
//   CR1: RE = bit 2 (0x4), TE = bit 3 (0x8), UE = bit 13 (0x2000)
//   SR : PE = bit 0 (0x01), FE = bit 1 (0x02), NF = bit 2 (0x04), ORE = bit 3 (0x08),
//        IDLE = bit 4 (0x10), RXNE = bit 5 (0x20), TC = bit 6 (0x40), TXE = bit 7 (0x80)
//   CR2: STOP = bits 13:12 (0x3000)
#define CR1_UE_TE_RE   0x200Cu
#define CR1_UE_ONLY    0x2000u
#define CR1_TE_ONLY    0x0008u
#define SR_TXE         0x0080u
#define SR_RXNE        0x0020u
#define SR_PE          0x0001u
#define SR_FE          0x0002u
#define SR_NF          0x0004u
#define SR_ORE         0x0008u
#define CR1_UE_RE      0x2004u
#define CR1_UE_TE      0x2008u
#define CR1_RE_ONLY    0x0004u
static USART_TypeDef usart;
static Uart_t uart;
#define APB1_HZ 45000000u      // USART2, USART3, UART4, UART5 after our clock setup
#define APB2_HZ 90000000u      // USART1, USART6

void setUp(void) {
    usart = (USART_TypeDef){0};
    uart = (Uart_t){.regs = &usart};
}

// uart_init for the fake register block, with the baud rate and clock the test is about
static Uart_Result_t init_uart_result(const uint32_t pclk_hz, const uint32_t baud) {
    const UART_CONFIG config = {.baud_rate = baud};

    return uart_init(&uart, &usart, &config, pclk_hz);
}

static UART_STATUS init_uart(const uint32_t pclk_hz, const uint32_t baud) {
    return init_uart_result(pclk_hz, baud).status;
}

void tearDown(void) {}

/* ---- the numbers we will really use ----------------------------------- */

void test_calc_brr_apb1_115200_gives_391(void) {
    // 45 000 000 / 115 200 = 390.625  ->  391 = 0x187 (mantissa 24, fraction 7)
    TEST_ASSERT_EQUAL_HEX32(0x187u, uart_calc_brr(APB1_HZ, 115200u));
}

void test_calc_brr_apb2_115200_gives_781(void) {
    // 90 000 000 / 115 200 = 781.25  ->  781
    TEST_ASSERT_EQUAL_UINT32(781u, uart_calc_brr(APB2_HZ, 115200u));
}

typedef struct {
    uint32_t fck;
    uint32_t baud;
    uint32_t expected;
} brr_case_t;

static const brr_case_t common_bauds[] = {
    {APB1_HZ,    9600u, 4688u},   // 4687.5   exactly half: rounds up
    {APB1_HZ,   19200u, 2344u},   // 2343.75
    {APB1_HZ,   38400u, 1172u},   // 1171.875
    {APB1_HZ,   57600u,  781u},   //  781.25
    {APB1_HZ,  115200u,  391u},   //  390.625
    {APB1_HZ,  230400u,  195u},   //  195.3125
    {APB1_HZ,  460800u,   98u},   //   97.65625
    {APB1_HZ,  921600u,   49u},   //   48.828125
};

void test_calc_brr_common_baud_rates_give_the_hand_computed_value(void) {
    for (uint32_t i = 0; i < sizeof common_bauds / sizeof common_bauds[0]; i++) {
        char msg[48];
        snprintf(msg, sizeof msg, "row %u, baud %u", (unsigned)i, (unsigned)common_bauds[i].baud);
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(
            common_bauds[i].expected,
            uart_calc_brr(common_bauds[i].fck, common_bauds[i].baud),
            msg);
    }
}

/* ---- rounding ---------------------------------------------------------- */

void test_calc_brr_fraction_above_half_rounds_up(void) {
    TEST_ASSERT_EQUAL_UINT32(391u, uart_calc_brr(APB1_HZ, 115200u));     // .625: truncating gives 390
}

void test_calc_brr_fraction_below_half_rounds_down(void) {
    TEST_ASSERT_EQUAL_UINT32(195u, uart_calc_brr(APB1_HZ, 230400u));     // .3125: always-round-up gives 196
}

void test_calc_brr_exact_half_rounds_up(void) {
    TEST_ASSERT_EQUAL_UINT32(4688u, uart_calc_brr(APB1_HZ, 9600u));      // 4687.5
}

void test_calc_brr_exact_division_gives_the_exact_value(void) {
    // 1 000 000 / 1 000 = 1000, no fraction
    TEST_ASSERT_EQUAL_UINT32(1000u, uart_calc_brr(1000000u, 1000u));
}

/* ---- the error of the real baud rate stays small ----------------------- */

void test_calc_brr_actual_baud_is_within_half_a_percent_for_the_common_rates(void) {
    // a property, not a literal: |fck/brr - baud| <= 0.5 % of baud
    static const uint32_t bauds[] = {9600u, 19200u, 38400u, 57600u, 115200u, 230400u, 460800u};

    for (uint32_t i = 0; i < sizeof bauds / sizeof bauds[0]; i++) {
        uint32_t brr = uart_calc_brr(APB1_HZ, bauds[i]);
        TEST_ASSERT_NOT_EQUAL_UINT32(0u, brr);

        uint32_t actual = APB1_HZ / brr;
        uint32_t diff = actual > bauds[i] ? actual - bauds[i] : bauds[i] - actual;

        char msg[48];
        snprintf(msg, sizeof msg, "baud %u, actual %u", (unsigned)bauds[i], (unsigned)actual);
        TEST_ASSERT_TRUE_MESSAGE(diff * 1000u <= bauds[i] * 5u, msg);
    }
}

/* ---- values that cannot be programmed: 0 ------------------------------- */

void test_calc_brr_baud_0_gives_0_and_does_not_divide_by_zero(void) {
    TEST_ASSERT_EQUAL_UINT32(0u, uart_calc_brr(APB1_HZ, 0u));
}

void test_calc_brr_clock_0_gives_0(void) {
    TEST_ASSERT_EQUAL_UINT32(0u, uart_calc_brr(0u, 115200u));
}

void test_calc_brr_baud_above_fck_over_16_gives_0(void) {
    // 45 000 000 / 3 000 000 = 15: the mantissa would be 0
    TEST_ASSERT_EQUAL_UINT32(0u, uart_calc_brr(APB1_HZ, 3000000u));
}

void test_calc_brr_fastest_valid_baud_gives_16(void) {
    // 45 000 000 / 2 812 500 = 16.0 exactly: mantissa 1, fraction 0
    TEST_ASSERT_EQUAL_UINT32(16u, uart_calc_brr(APB1_HZ, 2812500u));
}

void test_calc_brr_largest_divider_that_fits_16_bits_is_accepted(void) {
    // 655 350 / 10 = 65 535 = 0xFFFF
    TEST_ASSERT_EQUAL_HEX32(0xFFFFu, uart_calc_brr(655350u, 10u));
}

void test_calc_brr_divider_one_above_16_bits_gives_0(void) {
    // 655 360 / 10 = 65 536 = 0x10000, one too many for the register
    TEST_ASSERT_EQUAL_UINT32(0u, uart_calc_brr(655360u, 10u));
}

void test_calc_brr_very_slow_baud_gives_0(void) {
    // 45 000 000 / 100 = 450 000, far above 0xFFFF
    TEST_ASSERT_EQUAL_UINT32(0u, uart_calc_brr(APB1_HZ, 100u));
}

/* ---- arithmetic safety ------------------------------------------------- */

void test_calc_brr_huge_clock_does_not_overflow_the_rounding_sum(void) {
    // 4 294 967 295 / 100 000 000 = 42.95 -> 43.
    // fck + baud/2 would be 4 344 967 295, which does not fit in 32 bits:
    // a plain (fck + baud/2) / baud in uint32_t wraps and returns 0
    TEST_ASSERT_EQUAL_UINT32(43u, uart_calc_brr(0xFFFFFFFFu, 100000000u));
}

/* ================================================================== */
/* uart_init                                                           */
/*                                                                     */
/* Rules: BRR = uart_calc_brr(fck, baud). The USART is left in 8N1,    */
/* polling mode: CR1 = UE|TE|RE exactly, CR2 stop bits = 00, CR3 = 0. */
/* A clock/baud pair that cannot be programmed returns                */
/* UART_ERR_BRR and no register is touched.                        */
/* ================================================================== */

void test_uart_init_valid_clock_and_baud_returns_ok(void) {
    TEST_ASSERT_EQUAL(UART_OK, init_uart(45000000u, 115200u));
}

void test_uart_init_apb1_115200_writes_brr_0x187(void) {
    init_uart(45000000u, 115200u);
    TEST_ASSERT_EQUAL_HEX32(0x187u, usart.BRR);
}

void test_uart_init_apb2_9600_writes_brr_0x249f(void) {
    // 90 000 000 / 9 600 = 9375 = 0x249F; swapping clock and baud would not give this
    init_uart(90000000u, 9600u);
    TEST_ASSERT_EQUAL_HEX32(0x249Fu, usart.BRR);
}

void test_uart_init_cr1_is_exactly_ue_te_re_and_replaces_the_old_value(void) {
    usart.CR1 = 0xFFFFFFFFu;     // parity, 9-bit word, interrupts... all on before
    init_uart(45000000u, 115200u);
    TEST_ASSERT_EQUAL_HEX32(CR1_UE_TE_RE, usart.CR1);
}

void test_uart_init_selects_one_stop_bit(void) {
    usart.CR2 = 0xFFFFFFFFu;
    init_uart(45000000u, 115200u);
    TEST_ASSERT_EQUAL_HEX32(0u, usart.CR2 & 0x3000u);
}

void test_uart_init_clears_cr3_no_flow_control_no_dma_no_error_interrupt(void) {
    usart.CR3 = 0xFFFFFFFFu;
    init_uart(45000000u, 115200u);
    TEST_ASSERT_EQUAL_HEX32(0u, usart.CR3);
}

void test_uart_init_does_not_send_anything(void) {
    usart.DR = 0x5Au;
    init_uart(45000000u, 115200u);
    TEST_ASSERT_EQUAL_HEX32(0x5Au, usart.DR);
}

static void fill_with_marker(void) {
    usart.BRR = 0xAAAAu;
    usart.CR1 = 0x1234u;
    usart.CR2 = 0x5678u;
    usart.CR3 = 0x0ABCu;
}

static void expect_marker_untouched(void) {
    TEST_ASSERT_EQUAL_HEX32(0xAAAAu, usart.BRR);
    TEST_ASSERT_EQUAL_HEX32(0x1234u, usart.CR1);
    TEST_ASSERT_EQUAL_HEX32(0x5678u, usart.CR2);
    TEST_ASSERT_EQUAL_HEX32(0x0ABCu, usart.CR3);
}

void test_uart_init_baud_0_returns_invalid_brr_and_leaves_registers_alone(void) {
    fill_with_marker();
    TEST_ASSERT_EQUAL(UART_ERR_BRR, init_uart(45000000u, 0u));
    expect_marker_untouched();
}

void test_uart_init_clock_0_returns_invalid_brr_and_leaves_registers_alone(void) {
    fill_with_marker();
    TEST_ASSERT_EQUAL(UART_ERR_BRR, init_uart(0u, 115200u));
    expect_marker_untouched();
}

void test_uart_init_baud_too_high_for_the_clock_returns_invalid_brr_and_leaves_registers_alone(void) {
    // 45 000 000 / 3 000 000 = 15: mantissa 0, cannot be programmed
    fill_with_marker();
    TEST_ASSERT_EQUAL(UART_ERR_BRR, init_uart(45000000u, 3000000u));
    expect_marker_untouched();
}

void test_uart_init_baud_too_low_for_the_clock_returns_invalid_brr_and_leaves_registers_alone(void) {
    // 45 000 000 / 100 = 450 000: does not fit in 16 bits
    fill_with_marker();
    TEST_ASSERT_EQUAL(UART_ERR_BRR, init_uart(45000000u, 100u));
    expect_marker_untouched();
}

/* ================================================================== */
/* uart_write_byte_sync                                                */
/*                                                                     */
/* Rules:                                                              */
/*  - UE or TE clear     -> UART_ERR_NOT_ENABLED, DR untouched, no waiting */
/*  - TXE never gets set -> UART_ERR_TIMEOUT, DR untouched           */
/*  - otherwise DR = byte (exactly, 8 bits) -> UART_OK           */
/*  - nothing else is modified; RE is not needed to transmit           */
/* ================================================================== */

static void ready_to_transmit(void) {
    usart.CR1 = CR1_UE_TE_RE;
    usart.SR = SR_TXE;
}

void test_write_byte_sync_txe_set_writes_the_byte_to_dr_and_returns_ok(void) {
    ready_to_transmit();
    TEST_ASSERT_EQUAL(UART_OK, uart_write_byte_sync(&uart, 0x41u).status);   // 'A'
    TEST_ASSERT_EQUAL_HEX32(0x41u, usart.DR);
}

void test_write_byte_sync_every_byte_value_arrives_in_dr_unchanged(void) {
    static const uint8_t values[] = {0x00u, 0x01u, 0x7Fu, 0x80u, 0xFFu};   // 0x80/0xFF: no sign extension

    for (uint32_t i = 0; i < sizeof values; i++) {
        char msg[32];
        snprintf(msg, sizeof msg, "byte 0x%02X", (unsigned)values[i]);

        ready_to_transmit();
        usart.DR = 0x1FFu;    // leftover from an earlier byte
        TEST_ASSERT_EQUAL_MESSAGE(UART_OK, uart_write_byte_sync(&uart, values[i]).status, msg);
        TEST_ASSERT_EQUAL_HEX32_MESSAGE((uint32_t)values[i], usart.DR, msg);
    }
}

void test_write_byte_sync_txe_clear_times_out_and_does_not_touch_dr(void) {
    usart.CR1 = CR1_UE_TE_RE;
    usart.SR = 0u;
    usart.DR = 0x55u;
    TEST_ASSERT_EQUAL(UART_ERR_TIMEOUT, uart_write_byte_sync(&uart, 0x41u).status);
    TEST_ASSERT_EQUAL_HEX32(0x55u, usart.DR);
}

void test_write_byte_sync_other_status_bits_do_not_count_as_txe(void) {
    // RXNE (0x20) and TC (0x40) set, TXE (0x80) clear
    usart.CR1 = CR1_UE_TE_RE;
    usart.SR = 0x60u;
    usart.DR = 0x55u;
    TEST_ASSERT_EQUAL(UART_ERR_TIMEOUT, uart_write_byte_sync(&uart, 0x41u).status);
    TEST_ASSERT_EQUAL_HEX32(0x55u, usart.DR);
}

void test_write_byte_sync_ue_clear_returns_not_ena_and_does_not_touch_dr(void) {
    usart.CR1 = CR1_TE_ONLY;
    usart.SR = SR_TXE;
    usart.DR = 0x55u;
    TEST_ASSERT_EQUAL(UART_ERR_NOT_ENABLED, uart_write_byte_sync(&uart, 0x41u).status);
    TEST_ASSERT_EQUAL_HEX32(0x55u, usart.DR);
}

void test_write_byte_sync_te_clear_returns_not_ena_and_does_not_touch_dr(void) {
    usart.CR1 = CR1_UE_ONLY;
    usart.SR = SR_TXE;
    usart.DR = 0x55u;
    TEST_ASSERT_EQUAL(UART_ERR_NOT_ENABLED, uart_write_byte_sync(&uart, 0x41u).status);
    TEST_ASSERT_EQUAL_HEX32(0x55u, usart.DR);
}

void test_write_byte_sync_uart_never_initialized_returns_not_ena(void) {
    // everything zero, as after reset: the transmitter is off
    TEST_ASSERT_EQUAL(UART_ERR_NOT_ENABLED, uart_write_byte_sync(&uart, 0x41u).status);
}

void test_write_byte_sync_disabled_transmitter_is_not_ena_even_when_txe_is_clear(void) {
    // the enable check comes first: NOT_ENA, not TIMEOUT
    usart.CR1 = 0u;
    usart.SR = 0u;
    TEST_ASSERT_EQUAL(UART_ERR_NOT_ENABLED, uart_write_byte_sync(&uart, 0x41u).status);
}

void test_write_byte_sync_receiver_off_does_not_prevent_sending(void) {
    usart.CR1 = 0x2008u;     // UE | TE, no RE
    usart.SR = SR_TXE;
    TEST_ASSERT_EQUAL(UART_OK, uart_write_byte_sync(&uart, 0x41u).status);
    TEST_ASSERT_EQUAL_HEX32(0x41u, usart.DR);
}

void test_write_byte_sync_does_not_change_any_other_register(void) {
    ready_to_transmit();
    usart.BRR = 0x187u;
    usart.CR2 = 0u;
    usart.CR3 = 0u;
    (void)uart_write_byte_sync(&uart, 0x41u).status;
    TEST_ASSERT_EQUAL_HEX32(0x187u, usart.BRR);
    TEST_ASSERT_EQUAL_HEX32(CR1_UE_TE_RE, usart.CR1);
    TEST_ASSERT_EQUAL_HEX32(0u, usart.CR2);
    TEST_ASSERT_EQUAL_HEX32(0u, usart.CR3);
    TEST_ASSERT_EQUAL_HEX32(SR_TXE, usart.SR);
}

/* ================================================================== */
/* uart_read_byte_sync                                                 */
/*                                                                     */
/* Rules:                                                              */
/*  - UE or RE clear     -> UART_ERR_NOT_ENABLED, value 0, no waiting     */
/*  - RXNE never set     -> UART_ERR_TIMEOUT, value 0                 */
/*    (error flags without RXNE are not looked at)                     */
/*  - RXNE set and exactly one of PE/FE/NF/ORE -> that error, value 0  */
/*    (the damaged byte is not handed over)                            */
/*  - otherwise UART_OK and value = the low 8 bits of DR          */
/*  - TXE, TC, IDLE are not errors; TE is not needed to receive        */
/*  - no register is changed (reading SR then DR is what clears flags) */
/* ================================================================== */

static void byte_has_arrived(uint32_t dr) {
    usart.CR1 = CR1_UE_TE_RE;
    usart.SR = SR_RXNE;
    usart.DR = dr;
}

void test_read_byte_sync_rxne_set_returns_the_byte_in_dr_with_ok(void) {
    byte_has_arrived(0x41u);     // 'A'
    uint8_t value = 0u;
    Uart_Result_t r = uart_read_byte_sync(&uart, &value);
    TEST_ASSERT_EQUAL(UART_OK, r.status);
    TEST_ASSERT_EQUAL_HEX32(0x41u, (uint32_t)value);
}

void test_read_byte_sync_every_byte_value_comes_back_unchanged(void) {
    static const uint8_t values[] = {0x00u, 0x01u, 0x7Fu, 0x80u, 0xFFu};

    for (uint32_t i = 0; i < sizeof values; i++) {
        char msg[32];
        snprintf(msg, sizeof msg, "byte 0x%02X", (unsigned)values[i]);

        byte_has_arrived(values[i]);
        uint8_t value = 0u;
    Uart_Result_t r = uart_read_byte_sync(&uart, &value);
        TEST_ASSERT_EQUAL_MESSAGE(UART_OK, r.status, msg);
        TEST_ASSERT_EQUAL_HEX32_MESSAGE((uint32_t)values[i], (uint32_t)value, msg);
    }
}

void test_read_byte_sync_only_the_low_8_bits_of_dr_are_the_value(void) {
    byte_has_arrived(0x1A5u);    // DR is 9 bits wide: bit 8 must not leak into the byte
    uint8_t value = 0u;
    Uart_Result_t r = uart_read_byte_sync(&uart, &value);
    TEST_ASSERT_EQUAL(UART_OK, r.status);
    TEST_ASSERT_EQUAL_HEX32(0xA5u, (uint32_t)value);
}

void test_read_byte_sync_rxne_clear_times_out_with_value_0(void) {
    usart.CR1 = CR1_UE_TE_RE;
    usart.SR = 0u;
    usart.DR = 0x55u;
    uint8_t value = 0u;
    Uart_Result_t r = uart_read_byte_sync(&uart, &value);
    TEST_ASSERT_EQUAL(UART_ERR_TIMEOUT, r.status);
    TEST_ASSERT_EQUAL_HEX32(0u, (uint32_t)value);
}

void test_read_byte_sync_error_flag_without_rxne_is_a_timeout_not_an_error(void) {
    usart.CR1 = CR1_UE_TE_RE;
    usart.SR = SR_ORE;
    usart.DR = 0x55u;
    uint8_t value = 0u;
    Uart_Result_t r = uart_read_byte_sync(&uart, &value);
    TEST_ASSERT_EQUAL(UART_ERR_TIMEOUT, r.status);
}

void test_read_byte_sync_ue_clear_returns_not_ena_with_value_0(void) {
    usart.CR1 = CR1_RE_ONLY;
    usart.SR = SR_RXNE;
    usart.DR = 0x41u;
    uint8_t value = 0u;
    Uart_Result_t r = uart_read_byte_sync(&uart, &value);
    TEST_ASSERT_EQUAL(UART_ERR_NOT_ENABLED, r.status);
    TEST_ASSERT_EQUAL_HEX32(0u, (uint32_t)value);
}

void test_read_byte_sync_re_clear_returns_not_ena_with_value_0(void) {
    usart.CR1 = CR1_UE_TE;
    usart.SR = SR_RXNE;
    usart.DR = 0x41u;
    uint8_t value = 0u;
    Uart_Result_t r = uart_read_byte_sync(&uart, &value);
    TEST_ASSERT_EQUAL(UART_ERR_NOT_ENABLED, r.status);
    TEST_ASSERT_EQUAL_HEX32(0u, (uint32_t)value);
}

void test_read_byte_sync_uart_never_initialized_returns_not_ena(void) {
    uint8_t value = 0u;
    Uart_Result_t r = uart_read_byte_sync(&uart, &value);
    TEST_ASSERT_EQUAL(UART_ERR_NOT_ENABLED, r.status);
}

void test_read_byte_sync_disabled_receiver_is_not_ena_even_when_rxne_is_clear(void) {
    // the enable check comes first: NOT_ENA, not TIMEOUT
    usart.CR1 = 0u;
    usart.SR = 0u;
    uint8_t value = 0u;
    Uart_Result_t r = uart_read_byte_sync(&uart, &value);
    TEST_ASSERT_EQUAL(UART_ERR_NOT_ENABLED, r.status);
}

void test_read_byte_sync_transmitter_off_does_not_prevent_receiving(void) {
    usart.CR1 = CR1_UE_RE;
    usart.SR = SR_RXNE;
    usart.DR = 0x41u;
    uint8_t value = 0u;
    Uart_Result_t r = uart_read_byte_sync(&uart, &value);
    TEST_ASSERT_EQUAL(UART_OK, r.status);
    TEST_ASSERT_EQUAL_HEX32(0x41u, (uint32_t)value);
}

typedef struct {
    uint32_t sr_flag;
    UART_STATUS expected;
    const char *name;
} read_error_case_t;

static const read_error_case_t read_error_cases[] = {
    {SR_PE,  UART_ERR_PARITY,  "parity error"},
    {SR_FE,  UART_ERR_FRAMING,  "framing error"},
    {SR_NF,  UART_ERR_NOISE,  "noise"},
    {SR_ORE, UART_ERR_OVERRUN, "overrun"},
};

void test_read_byte_sync_each_error_flag_with_rxne_gives_its_error_and_value_0(void) {
    for (uint32_t i = 0; i < sizeof read_error_cases / sizeof read_error_cases[0]; i++) {
        usart.CR1 = CR1_UE_TE_RE;
        usart.SR = SR_RXNE | read_error_cases[i].sr_flag;
        usart.DR = 0x41u;       // the damaged byte must not be handed over

        uint8_t value = 0u;
    Uart_Result_t r = uart_read_byte_sync(&uart, &value);

        TEST_ASSERT_EQUAL_MESSAGE(read_error_cases[i].expected, r.status, read_error_cases[i].name);
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(0u, (uint32_t)value, read_error_cases[i].name);
    }
}

void test_read_byte_sync_two_error_flags_at_once_are_still_an_error_with_value_0(void) {
    // which one is reported is not specified, only that the byte is not accepted
    usart.CR1 = CR1_UE_TE_RE;
    usart.SR = SR_RXNE | SR_FE | SR_ORE;
    usart.DR = 0x41u;
    uint8_t value = 0u;
    Uart_Result_t r = uart_read_byte_sync(&uart, &value);
    TEST_ASSERT_NOT_EQUAL(UART_OK, r.status);
    TEST_ASSERT_EQUAL_HEX32(0u, (uint32_t)value);
}

void test_read_byte_sync_idle_tc_and_txe_are_not_errors(void) {
    usart.CR1 = CR1_UE_TE_RE;
    usart.SR = SR_RXNE | 0x10u | 0x40u | SR_TXE;     // IDLE, TC, TXE
    usart.DR = 0x41u;
    uint8_t value = 0u;
    Uart_Result_t r = uart_read_byte_sync(&uart, &value);
    TEST_ASSERT_EQUAL(UART_OK, r.status);
    TEST_ASSERT_EQUAL_HEX32(0x41u, (uint32_t)value);
}

void test_read_byte_sync_does_not_write_any_register(void) {
    usart.BRR = 0x187u;
    byte_has_arrived(0x41u);
    USART_TypeDef before = usart;

    uint8_t ignored;
    (void)uart_read_byte_sync(&uart, &ignored);

    TEST_ASSERT_EQUAL_MEMORY(&before, &usart, sizeof usart);
}

/* ---- the handle -------------------------------------------------------- */

void test_init_keeps_the_registers_the_config_and_the_clock_in_the_handle(void) {
    uart = (Uart_t){0};

    TEST_ASSERT_EQUAL(UART_OK, init_uart(45000000u, 115200u));
    TEST_ASSERT_EQUAL_PTR(&usart, uart.regs);
    TEST_ASSERT_EQUAL_UINT32(115200u, uart.config.baud_rate);
    TEST_ASSERT_EQUAL_UINT32(45000000u, uart.pclk_hz);
}

void test_init_failure_leaves_the_handle_alone(void) {
    uart = (Uart_t){.pclk_hz = 7u};

    TEST_ASSERT_EQUAL(UART_ERR_BRR, init_uart(45000000u, 0u));
    TEST_ASSERT_NULL(uart.regs);
    TEST_ASSERT_EQUAL_UINT32(7u, uart.pclk_hz);
}

void test_init_null_arguments_touch_nothing(void) {
    const UART_CONFIG config = {.baud_rate = 115200u};

    TEST_ASSERT_EQUAL(UART_ERR_NULL, uart_init(nullptr, &usart, &config, 45000000u).status);
    TEST_ASSERT_EQUAL(UART_ERR_NULL, uart_init(&uart, nullptr, &config, 45000000u).status);
    TEST_ASSERT_EQUAL(UART_ERR_NULL, uart_init(&uart, &usart, nullptr, 45000000u).status);
    TEST_ASSERT_EQUAL_HEX32(0u, usart.CR1);
    TEST_ASSERT_EQUAL_HEX32(0u, usart.BRR);
}

void test_reset_switches_everything_off(void) {
    (void)init_uart(45000000u, 115200u);
    usart.CR2 = 0x3000u;
    usart.CR3 = 0x1u;

    uart_reset(&uart);

    TEST_ASSERT_EQUAL_HEX32(0u, usart.CR1);
    TEST_ASSERT_EQUAL_HEX32(0u, usart.CR2);
    TEST_ASSERT_EQUAL_HEX32(0u, usart.CR3);
    TEST_ASSERT_EQUAL_HEX32(0u, usart.BRR);
}

/* ---- what an interrupt service routine builds on ------------------------ */

void test_flags_are_the_sr_bits_under_our_names(void) {
    usart.SR = 0xFFu;

    const uint32_t flags = uart_flags(&uart);

    TEST_ASSERT_EQUAL_HEX32(SR_PE,   flags & UART_FLAG_PE);
    TEST_ASSERT_EQUAL_HEX32(SR_FE,   flags & UART_FLAG_FE);
    TEST_ASSERT_EQUAL_HEX32(SR_NF,   flags & UART_FLAG_NF);
    TEST_ASSERT_EQUAL_HEX32(SR_ORE,  flags & UART_FLAG_ORE);
    TEST_ASSERT_EQUAL_HEX32(SR_RXNE, flags & UART_FLAG_RXNE);
    TEST_ASSERT_EQUAL_HEX32(0x40u,   flags & UART_FLAG_TC);
    TEST_ASSERT_EQUAL_HEX32(SR_TXE,  flags & UART_FLAG_TXE);
}

void test_flags_reports_only_what_is_set(void) {
    usart.SR = SR_RXNE | SR_FE;

    TEST_ASSERT_EQUAL_HEX32(SR_RXNE | SR_FE, uart_flags(&uart));
}

void test_read_data_returns_the_low_byte_of_dr(void) {
    usart.DR = 0x1234u;

    TEST_ASSERT_EQUAL_HEX8(0x34u, uart_read_data(&uart));
}

void test_write_data_goes_straight_to_dr_without_waiting(void) {
    usart.SR = 0u;              // TXE clear: the sync write would time out, this one must not

    uart_write_data(&uart, 0x5Au);

    TEST_ASSERT_EQUAL_HEX32(0x5Au, usart.DR);
}

void test_irq_enable_sets_only_its_own_bit(void) {
    usart.CR1 = CR1_UE_TE_RE;

    uart_irq_enable(&uart, UART_IRQ_RXNE);
    TEST_ASSERT_EQUAL_HEX32(CR1_UE_TE_RE | 0x20u, usart.CR1);

    uart_irq_enable(&uart, UART_IRQ_TXE);
    TEST_ASSERT_EQUAL_HEX32(CR1_UE_TE_RE | 0x20u | 0x80u, usart.CR1);

    uart_irq_enable(&uart, UART_IRQ_TC);
    TEST_ASSERT_EQUAL_HEX32(CR1_UE_TE_RE | 0x20u | 0x80u | 0x40u, usart.CR1);
}

void test_irq_disable_clears_only_its_own_bit(void) {
    usart.CR1 = CR1_UE_TE_RE | 0x20u | 0x80u;

    uart_irq_disable(&uart, UART_IRQ_TXE);

    TEST_ASSERT_EQUAL_HEX32(CR1_UE_TE_RE | 0x20u, usart.CR1);
}

void test_irq_enabled_reads_the_bit(void) {
    usart.CR1 = CR1_UE_TE_RE | 0x80u;

    TEST_ASSERT_TRUE(uart_irq_enabled(&uart, UART_IRQ_TXE));
    TEST_ASSERT_FALSE(uart_irq_enabled(&uart, UART_IRQ_RXNE));
    TEST_ASSERT_FALSE(uart_irq_enabled(&uart, UART_IRQ_TC));
}

void test_wait_tx_complete_returns_once_tc_is_set(void) {
    usart.SR = 0x40u;

    TEST_ASSERT_EQUAL(UART_OK, uart_wait_tx_complete(&uart, 10u).status);
}

void test_wait_tx_complete_times_out_while_the_last_byte_is_still_going_out(void) {
    usart.SR = SR_TXE;          // the data register is free, but the shift register is not done

    TEST_ASSERT_EQUAL(UART_ERR_TIMEOUT, uart_wait_tx_complete(&uart, 10u).status);
}


/* ---- the result: operation, code, line ---------------------------------- */

void test_results_of_a_success_are_clean(void) {
    const Uart_Result_t init = init_uart_result(45000000u, 115200u);
    usart.SR = SR_TXE;
    const Uart_Result_t write = uart_write_byte_sync(&uart, 0x41u);
    usart.SR = SR_RXNE;
    uint8_t value;
    const Uart_Result_t read = uart_read_byte_sync(&uart, &value);

    TEST_ASSERT_EQUAL(UART_OP_INIT, init.operation);
    TEST_ASSERT_EQUAL(UART_OP_WRITE, write.operation);
    TEST_ASSERT_EQUAL(UART_OP_READ, read.operation);
    TEST_ASSERT_EQUAL_UINT32(0u, init.code + write.code + read.code);
    TEST_ASSERT_EQUAL_UINT32(0u, init.line + write.line + read.line);
}

void test_init_failure_names_the_operation_and_the_line(void) {
    const Uart_Result_t result = init_uart_result(45000000u, 0u);

    TEST_ASSERT_EQUAL(UART_ERR_BRR, result.status);
    TEST_ASSERT_EQUAL(UART_OP_INIT, result.operation);
    TEST_ASSERT_NOT_EQUAL_UINT32(0u, result.line);
}

void test_read_error_carries_the_sr_in_the_code_and_hands_over_no_byte(void) {
    usart.CR1 = CR1_UE_RE;
    usart.SR = SR_RXNE | SR_FE;
    usart.DR = 0x41u;
    uint8_t value = 0xEEu;

    const Uart_Result_t result = uart_read_byte_sync(&uart, &value);

    TEST_ASSERT_EQUAL(UART_ERR_FRAMING, result.status);
    TEST_ASSERT_EQUAL(UART_OP_READ, result.operation);
    TEST_ASSERT_EQUAL_HEX32(SR_RXNE | SR_FE, result.code);
    TEST_ASSERT_EQUAL_HEX8(0xEEu, value);                   // untouched
}

void test_read_timeout_carries_the_sr_in_the_code(void) {
    usart.CR1 = CR1_UE_RE;
    usart.SR = SR_TXE;
    uint8_t value = 0xEEu;

    const Uart_Result_t result = uart_read_byte_sync(&uart, &value);

    TEST_ASSERT_EQUAL(UART_ERR_TIMEOUT, result.status);
    TEST_ASSERT_EQUAL_HEX32(SR_TXE, result.code);
    TEST_ASSERT_EQUAL_HEX8(0xEEu, value);
}

void test_write_timeout_carries_the_sr_in_the_code(void) {
    usart.CR1 = CR1_UE_TE_RE;
    usart.SR = SR_RXNE;                                      // TXE never set

    const Uart_Result_t result = uart_write_byte_sync(&uart, 0x41u);

    TEST_ASSERT_EQUAL(UART_ERR_TIMEOUT, result.status);
    TEST_ASSERT_EQUAL(UART_OP_WRITE, result.operation);
    TEST_ASSERT_EQUAL_HEX32(SR_RXNE, result.code);
    TEST_ASSERT_EQUAL_HEX32(0u, usart.DR);
}

void test_sync_calls_with_null_arguments_touch_nothing(void) {
    uint8_t value = 0xEEu;
    Uart_t no_regs = {0};

    TEST_ASSERT_EQUAL(UART_ERR_NULL, uart_write_byte_sync(nullptr, 0x41u).status);
    TEST_ASSERT_EQUAL(UART_ERR_NULL, uart_write_byte_sync(&no_regs, 0x41u).status);
    TEST_ASSERT_EQUAL(UART_ERR_NULL, uart_read_byte_sync(nullptr, &value).status);
    TEST_ASSERT_EQUAL(UART_ERR_NULL, uart_read_byte_sync(&no_regs, &value).status);
    TEST_ASSERT_EQUAL(UART_ERR_NULL, uart_read_byte_sync(&uart, nullptr).status);
    TEST_ASSERT_EQUAL_HEX32(0u, usart.DR);
    TEST_ASSERT_EQUAL_HEX8(0xEEu, value);
}

void test_wait_tx_complete_timeout_names_the_operation(void) {
    usart.SR = SR_TXE;

    const Uart_Result_t result = uart_wait_tx_complete(&uart, 10u);

    TEST_ASSERT_EQUAL(UART_ERR_TIMEOUT, result.status);
    TEST_ASSERT_EQUAL(UART_OP_WAIT_TC, result.operation);
    TEST_ASSERT_EQUAL_HEX32(SR_TXE, result.code);
}

/* ---- DMA requests (CR3: EIE = bit 0 (0x01), HDSEL = bit 3 (0x08), DMAR = bit 6 (0x40), -------
 * DMAT = bit 7 (0x80), ONEBIT = bit 11 (0x800)) ---------------------------------------------- */

#define CR3_EIE     0x0001u
#define CR3_HDSEL   0x0008u
#define CR3_DMAR    0x0040u
#define CR3_DMAT    0x0080u
#define CR3_ONEBIT  0x0800u

void test_dma_enable_rx_sets_dmar_and_the_error_interrupt(void) {
    (void)init_uart(APB1_HZ, 115200u);

    uart_dma_enable(&uart, UART_DMA_RX);

    TEST_ASSERT_EQUAL_HEX32(CR3_DMAR | CR3_EIE, usart.CR3);
}

void test_dma_enable_tx_sets_only_dmat(void) {
    (void)init_uart(APB1_HZ, 115200u);

    uart_dma_enable(&uart, UART_DMA_TX);

    TEST_ASSERT_EQUAL_HEX32(CR3_DMAT, usart.CR3);
}

void test_dma_enable_both_sets_both_requests_and_the_error_interrupt(void) {
    (void)init_uart(APB1_HZ, 115200u);

    uart_dma_enable(&uart, (UART_DMA)(UART_DMA_RX | UART_DMA_TX));

    TEST_ASSERT_EQUAL_HEX32(CR3_DMAR | CR3_DMAT | CR3_EIE, usart.CR3);
}

void test_dma_enable_keeps_the_other_cr3_bits(void) {
    (void)init_uart(APB1_HZ, 115200u);
    usart.CR3 = CR3_HDSEL | CR3_ONEBIT;

    uart_dma_enable(&uart, UART_DMA_RX);

    TEST_ASSERT_EQUAL_HEX32(CR3_HDSEL | CR3_ONEBIT | CR3_DMAR | CR3_EIE, usart.CR3);
}

void test_dma_enable_twice_is_the_same_as_once(void) {
    (void)init_uart(APB1_HZ, 115200u);

    uart_dma_enable(&uart, UART_DMA_RX);
    uart_dma_enable(&uart, UART_DMA_RX);

    TEST_ASSERT_EQUAL_HEX32(CR3_DMAR | CR3_EIE, usart.CR3);
}

void test_dma_enable_ignores_bits_that_are_not_requests(void) {
    (void)init_uart(APB1_HZ, 115200u);

    uart_dma_enable(&uart, (UART_DMA)CR3_HDSEL);                      // half duplex is not ours to set
    TEST_ASSERT_EQUAL_HEX32(0u, usart.CR3);

    uart_dma_enable(&uart, (UART_DMA)(UART_DMA_TX | CR3_ONEBIT | CR3_EIE));
    TEST_ASSERT_EQUAL_HEX32(CR3_DMAT, usart.CR3);                    // and EIE only comes with RX
}

void test_dma_enable_writes_only_cr3(void) {
    (void)init_uart(APB1_HZ, 115200u);
    const USART_TypeDef before = usart;

    uart_dma_enable(&uart, (UART_DMA)(UART_DMA_RX | UART_DMA_TX));
    usart.CR3 = before.CR3;

    TEST_ASSERT_EQUAL_MEMORY(&before, &usart, sizeof usart);
}

void test_dma_disable_rx_clears_dmar_and_the_error_interrupt_and_keeps_tx(void) {
    (void)init_uart(APB1_HZ, 115200u);
    uart_dma_enable(&uart, (UART_DMA)(UART_DMA_RX | UART_DMA_TX));

    uart_dma_disable(&uart, UART_DMA_RX);

    TEST_ASSERT_EQUAL_HEX32(CR3_DMAT, usart.CR3);
}

void test_dma_disable_tx_clears_dmat_and_keeps_the_error_interrupt_of_rx(void) {
    (void)init_uart(APB1_HZ, 115200u);
    uart_dma_enable(&uart, (UART_DMA)(UART_DMA_RX | UART_DMA_TX));

    uart_dma_disable(&uart, UART_DMA_TX);

    TEST_ASSERT_EQUAL_HEX32(CR3_DMAR | CR3_EIE, usart.CR3);
}

void test_dma_disable_keeps_the_other_cr3_bits_and_ignores_what_is_not_a_request(void) {
    (void)init_uart(APB1_HZ, 115200u);
    usart.CR3 = CR3_HDSEL | CR3_ONEBIT | CR3_DMAR | CR3_EIE;

    uart_dma_disable(&uart, (UART_DMA)(UART_DMA_RX | CR3_HDSEL));

    TEST_ASSERT_EQUAL_HEX32(CR3_HDSEL | CR3_ONEBIT, usart.CR3);
}

void test_dma_disable_of_what_is_not_enabled_changes_nothing(void) {
    (void)init_uart(APB1_HZ, 115200u);
    usart.CR3 = CR3_ONEBIT;

    uart_dma_disable(&uart, (UART_DMA)(UART_DMA_RX | UART_DMA_TX));

    TEST_ASSERT_EQUAL_HEX32(CR3_ONEBIT, usart.CR3);
}

void test_data_address_is_the_address_of_dr(void) {
    (void)init_uart(APB1_HZ, 115200u);

    TEST_ASSERT_EQUAL_UINT((uintptr_t)&usart.DR, uart_data_address(&uart));
}

void test_data_address_is_dr_at_offset_4_of_the_usart(void) {
    // SR at 0x00, DR at 0x04: the reference manual's register map
    TEST_ASSERT_EQUAL_UINT((uintptr_t)&usart + 4u, uart_data_address(&uart));
}

void test_reset_switches_the_dma_requests_off(void) {
    (void)init_uart(APB1_HZ, 115200u);
    uart_dma_enable(&uart, (UART_DMA)(UART_DMA_RX | UART_DMA_TX));

    uart_reset(&uart);

    TEST_ASSERT_EQUAL_HEX32(0u, usart.CR3);
}

// the tests of the DMA requests, run from main: keeps main under the size rule
static void run_dma_request_tests(void) {
    RUN_TEST(test_dma_enable_rx_sets_dmar_and_the_error_interrupt);
    RUN_TEST(test_dma_enable_tx_sets_only_dmat);
    RUN_TEST(test_dma_enable_both_sets_both_requests_and_the_error_interrupt);
    RUN_TEST(test_dma_enable_keeps_the_other_cr3_bits);
    RUN_TEST(test_dma_enable_twice_is_the_same_as_once);
    RUN_TEST(test_dma_enable_ignores_bits_that_are_not_requests);
    RUN_TEST(test_dma_enable_writes_only_cr3);
    RUN_TEST(test_dma_disable_rx_clears_dmar_and_the_error_interrupt_and_keeps_tx);
    RUN_TEST(test_dma_disable_tx_clears_dmat_and_keeps_the_error_interrupt_of_rx);
    RUN_TEST(test_dma_disable_keeps_the_other_cr3_bits_and_ignores_what_is_not_a_request);
    RUN_TEST(test_dma_disable_of_what_is_not_enabled_changes_nothing);
    RUN_TEST(test_data_address_is_the_address_of_dr);
    RUN_TEST(test_data_address_is_dr_at_offset_4_of_the_usart);
    RUN_TEST(test_reset_switches_the_dma_requests_off);
}

int main(void) {
    UNITY_BEGIN();

    RUN_TEST(test_calc_brr_apb1_115200_gives_391);
    RUN_TEST(test_calc_brr_apb2_115200_gives_781);
    RUN_TEST(test_calc_brr_common_baud_rates_give_the_hand_computed_value);

    RUN_TEST(test_calc_brr_fraction_above_half_rounds_up);
    RUN_TEST(test_calc_brr_fraction_below_half_rounds_down);
    RUN_TEST(test_calc_brr_exact_half_rounds_up);
    RUN_TEST(test_calc_brr_exact_division_gives_the_exact_value);

    RUN_TEST(test_calc_brr_actual_baud_is_within_half_a_percent_for_the_common_rates);

    RUN_TEST(test_calc_brr_baud_0_gives_0_and_does_not_divide_by_zero);
    RUN_TEST(test_calc_brr_clock_0_gives_0);
    RUN_TEST(test_calc_brr_baud_above_fck_over_16_gives_0);
    RUN_TEST(test_calc_brr_fastest_valid_baud_gives_16);
    RUN_TEST(test_calc_brr_largest_divider_that_fits_16_bits_is_accepted);
    RUN_TEST(test_calc_brr_divider_one_above_16_bits_gives_0);
    RUN_TEST(test_calc_brr_very_slow_baud_gives_0);

    RUN_TEST(test_calc_brr_huge_clock_does_not_overflow_the_rounding_sum);

    RUN_TEST(test_uart_init_valid_clock_and_baud_returns_ok);
    RUN_TEST(test_uart_init_apb1_115200_writes_brr_0x187);
    RUN_TEST(test_uart_init_apb2_9600_writes_brr_0x249f);
    RUN_TEST(test_uart_init_cr1_is_exactly_ue_te_re_and_replaces_the_old_value);
    RUN_TEST(test_uart_init_selects_one_stop_bit);
    RUN_TEST(test_uart_init_clears_cr3_no_flow_control_no_dma_no_error_interrupt);
    RUN_TEST(test_uart_init_does_not_send_anything);
    RUN_TEST(test_uart_init_baud_0_returns_invalid_brr_and_leaves_registers_alone);
    RUN_TEST(test_uart_init_clock_0_returns_invalid_brr_and_leaves_registers_alone);
    RUN_TEST(test_uart_init_baud_too_high_for_the_clock_returns_invalid_brr_and_leaves_registers_alone);
    RUN_TEST(test_uart_init_baud_too_low_for_the_clock_returns_invalid_brr_and_leaves_registers_alone);

    RUN_TEST(test_write_byte_sync_txe_set_writes_the_byte_to_dr_and_returns_ok);
    RUN_TEST(test_write_byte_sync_every_byte_value_arrives_in_dr_unchanged);
    RUN_TEST(test_write_byte_sync_txe_clear_times_out_and_does_not_touch_dr);
    RUN_TEST(test_write_byte_sync_other_status_bits_do_not_count_as_txe);
    RUN_TEST(test_write_byte_sync_ue_clear_returns_not_ena_and_does_not_touch_dr);
    RUN_TEST(test_write_byte_sync_te_clear_returns_not_ena_and_does_not_touch_dr);
    RUN_TEST(test_write_byte_sync_uart_never_initialized_returns_not_ena);
    RUN_TEST(test_write_byte_sync_disabled_transmitter_is_not_ena_even_when_txe_is_clear);
    RUN_TEST(test_write_byte_sync_receiver_off_does_not_prevent_sending);
    RUN_TEST(test_write_byte_sync_does_not_change_any_other_register);

    RUN_TEST(test_read_byte_sync_rxne_set_returns_the_byte_in_dr_with_ok);
    RUN_TEST(test_read_byte_sync_every_byte_value_comes_back_unchanged);
    RUN_TEST(test_read_byte_sync_only_the_low_8_bits_of_dr_are_the_value);
    RUN_TEST(test_read_byte_sync_rxne_clear_times_out_with_value_0);
    RUN_TEST(test_read_byte_sync_error_flag_without_rxne_is_a_timeout_not_an_error);
    RUN_TEST(test_read_byte_sync_ue_clear_returns_not_ena_with_value_0);
    RUN_TEST(test_read_byte_sync_re_clear_returns_not_ena_with_value_0);
    RUN_TEST(test_read_byte_sync_uart_never_initialized_returns_not_ena);
    RUN_TEST(test_read_byte_sync_disabled_receiver_is_not_ena_even_when_rxne_is_clear);
    RUN_TEST(test_read_byte_sync_transmitter_off_does_not_prevent_receiving);
    RUN_TEST(test_read_byte_sync_each_error_flag_with_rxne_gives_its_error_and_value_0);
    RUN_TEST(test_read_byte_sync_two_error_flags_at_once_are_still_an_error_with_value_0);
    RUN_TEST(test_read_byte_sync_idle_tc_and_txe_are_not_errors);
    RUN_TEST(test_read_byte_sync_does_not_write_any_register);

    RUN_TEST(test_init_keeps_the_registers_the_config_and_the_clock_in_the_handle);
    RUN_TEST(test_init_failure_leaves_the_handle_alone);
    RUN_TEST(test_init_null_arguments_touch_nothing);
    RUN_TEST(test_reset_switches_everything_off);
    run_dma_request_tests();
    RUN_TEST(test_flags_are_the_sr_bits_under_our_names);
    RUN_TEST(test_flags_reports_only_what_is_set);
    RUN_TEST(test_read_data_returns_the_low_byte_of_dr);
    RUN_TEST(test_write_data_goes_straight_to_dr_without_waiting);
    RUN_TEST(test_irq_enable_sets_only_its_own_bit);
    RUN_TEST(test_irq_disable_clears_only_its_own_bit);
    RUN_TEST(test_irq_enabled_reads_the_bit);
    RUN_TEST(test_wait_tx_complete_returns_once_tc_is_set);
    RUN_TEST(test_wait_tx_complete_times_out_while_the_last_byte_is_still_going_out);

    RUN_TEST(test_results_of_a_success_are_clean);
    RUN_TEST(test_init_failure_names_the_operation_and_the_line);
    RUN_TEST(test_read_error_carries_the_sr_in_the_code_and_hands_over_no_byte);
    RUN_TEST(test_read_timeout_carries_the_sr_in_the_code);
    RUN_TEST(test_write_timeout_carries_the_sr_in_the_code);
    RUN_TEST(test_sync_calls_with_null_arguments_touch_nothing);
    RUN_TEST(test_wait_tx_complete_timeout_names_the_operation);

    return UNITY_END();
}
