//
// Tests for the polling I2C master:
//   I2C_STATUS i2c_init(I2c_t *bus, I2C_TypeDef *i2c, const I2C_Config *config, uint32_t pclk_hz)
//   I2C_STATUS i2c_write_reg(I2c_t *bus, uint8_t addr, uint8_t reg, const uint8_t *data, size_t len)
//   I2C_STATUS i2c_read_regs(I2c_t *bus, uint8_t addr, uint8_t reg, uint8_t *buf, size_t len)
//
// Test naming convention:  test_<function>_<situation>_<what must be true>
//
// HOW THESE TESTS WORK
//   A plain fake register block never raises SB, ADDR, TXE, BTF or RXNE, so the
//   driver's polling loops cannot be run against it. Instead the driver's only
//   way of waiting, common_wait_for(), is replaced (linker option --wrap) by a
//   scripted fake, __wrap_common_wait_for() below. A test first writes the
//   SCRIPT: the exact waits it expects, in order, and for each one
//     - whether the wait succeeds or times out,
//     - which SR1 flags the "hardware" raises at that moment (an error flag),
//     - which byte appears in DR (a received byte).
//   When the driver reaches a wait, the fake
//     1. checks the register, mask and value against the script (wrong register,
//        or more waits than scripted: the test fails),
//     2. records a SNAPSHOT of CR1, DR and SR1 as the driver left them,
//     3. applies the scripted hardware event and returns the scripted result.
//   The snapshots are how the tests see WHEN something happened: "ACK is already
//   cleared when the driver waits for RXNE" is a statement about snapshot k.
//   After the call every test checks that the whole script was used.
//
// WHAT CANNOT BE TESTED ON THE HOST
//   Reading SR1 then SR2 to clear ADDR (a read with a side effect) and the
//   hardware clearing START/STOP by itself. A fake register has no side effects.
//   Those two are checked on the board with the MPU-6050.
//
// CONTRACT
//   Arguments: addr is the 7-bit address (0x68), the driver shifts it. A bad
//   argument returns I2C_ERR_ARG and touches no register and waits for nothing:
//     bus or bus->inner NULL, addr > 0x7F,
//     write: data NULL with len > 0           (len 0 is allowed: only the register byte)
//     read:  buf NULL, or len 0
//
//   i2c_init: validates, then asks i2c_calc_timing (failure: I2C_ERR_CONFIG, no
//   register touched). Writes CR2.FREQ [5:0], CCR [11:0] with F/S (bit 15) and
//   DUTY (bit 14), TRISE [5:0], and sets CR1.PE. Everything else in those
//   registers is kept. Stores the peripheral in bus->inner.
//
//   i2c_write_reg, in this order of waits (n = len). A byte is written to DR, then
//   the driver waits for TXE (the reference manual's EV8_1 / EV8 flow):
//        0  SR2.BUSY == 0         (still busy: I2C_ERR_BUSY, nothing was started)
//        1  SR1.SB                (after CR1.START; then DR = addr << 1)
//        2  SR1.ADDR              (ADDR cleared, then DR = reg)
//        3  SR1.TXE               (DR holds reg; then DR = data[0])
//      4..  SR1.TXE  (n - 1 more times, DR holds data[i - 1]; then the next byte)
//     last  SR1.BTF               (DR holds the last byte written), then CR1.STOP
//     which makes n + 1 TXE waits in total.
//
//   i2c_read_regs: the register pointer is written, then a repeated START:
//        0  BUSY == 0     1  SB     2  ADDR (DR = addr << 1)     3  TXE (DR = reg was written)
//        4  BTF           5  SB (repeated START)       6  ADDR (DR = (addr << 1) | 1)
//     and then, by length (the three cases of the F4 peripheral):
//      len 1:  ACK is cleared and STOP set during ADDR, then   RXNE
//      len 2:  POS and ACK set BEFORE the ADDR wait; ACK cleared right after ADDR;
//              BTF (both bytes arrived), STOP set, read, RXNE, read
//      len 3+: ACK stays set; RXNE for each byte until three are left; then
//              BTF (n-2 and n-1 arrived), ACK cleared, read n-2, STOP set,
//              RXNE read n-1, RXNE read n
//     Afterwards ACK is set and POS is clear again, ready for the next transfer.
//
//   Errors: a wait that times out is classified from SR1:
//        AF -> I2C_ERR_NACK     BERR -> I2C_ERR_BUS     ARLO -> I2C_ERR_ARBITRATION
//        none of them -> I2C_ERR_TIMEOUT
//   Every error after START releases the bus: the error flags are cleared in
//   SR1, CR1.STOP is set, and (read) ACK is set and POS clear again.
//   The exception is the first wait (BUSY): nothing was started, so CR1 is
//   not touched.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "unity.h"

#include "stm32f4xx.h"
#include "i2c.h"

/* ---------------------------------------------------------------- */
/* register bits, from the reference manual                          */
/* ---------------------------------------------------------------- */

#define CR1_PE      0x0001u
#define CR1_START   0x0100u
#define CR1_STOP    0x0200u
#define CR1_ACK     0x0400u
#define CR1_POS     0x0800u

#define SR1_SB      0x0001u
#define SR1_ADDR    0x0002u
#define SR1_BTF     0x0004u
#define SR1_RXNE    0x0040u
#define SR1_TXE     0x0080u
#define SR1_BERR    0x0100u
#define SR1_ARLO    0x0200u
#define SR1_AF      0x0400u

#define SR2_BUSY    0x0002u

#define SLAVE       0x68u                   // MPU-6050, AD0 low
#define SLAVE_W     0xD0u                   // 0x68 << 1
#define SLAVE_R     0xD1u                   // (0x68 << 1) | 1
#define REG         0x75u                   // WHO_AM_I

/* ---------------------------------------------------------------- */
/* the scripted wait                                                 */
/* ---------------------------------------------------------------- */

typedef struct {
    volatile uint32_t *reg;
    uint32_t mask;
    uint32_t value;
    bool result;
    uint32_t sr1_set;       // hardware event: SR1 bits that appear when this wait is reached
    bool load_dr;
    uint8_t dr;             // hardware event: a byte arrives in DR
} Step;

typedef struct {
    uint32_t cr1;
    uint32_t dr;
    uint32_t sr1;
} Snapshot;

#define MAX_STEPS 32

static I2C_TypeDef fake;
static I2c_t bus;

static Step script[MAX_STEPS];
static Snapshot snap[MAX_STEPS];
static size_t n_script;
static size_t n_seen;

bool __wrap_common_wait_for(const volatile uint32_t *reg, uint32_t mask, uint32_t value, uint32_t countdown) {
    (void)countdown;   // the polling limit is not what these tests are about
    char msg[96];

    snprintf(msg, sizeof msg, "driver waited %zu times, the script has %zu", n_seen + 1, n_script);
    TEST_ASSERT_TRUE_MESSAGE(n_seen < n_script, msg);

    const Step *s = &script[n_seen];

    snprintf(msg, sizeof msg, "wait #%zu: wrong register", n_seen);
    TEST_ASSERT_TRUE_MESSAGE((const volatile uint32_t *)s->reg == reg, msg);
    snprintf(msg, sizeof msg, "wait #%zu: wrong mask", n_seen);
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(s->mask, mask, msg);
    snprintf(msg, sizeof msg, "wait #%zu: wrong value", n_seen);
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(s->value, value, msg);

    snap[n_seen] = (Snapshot){ fake.CR1, fake.DR, fake.SR1 };

    fake.SR1 |= s->sr1_set;
    if (s->load_dr) {
        fake.DR = s->dr;
    }

    n_seen++;
    return s->result;
}

/* ---------------------------------------------------------------- */
/* building scripts                                                  */
/* ---------------------------------------------------------------- */

static void add(volatile uint32_t *reg, uint32_t mask, uint32_t value) {
    TEST_ASSERT_TRUE_MESSAGE(n_script < MAX_STEPS, "script too long");
    script[n_script++] = (Step){ .reg = reg, .mask = mask, .value = value, .result = true };
}

static void add_busy_clear(void) { add(&fake.SR2, SR2_BUSY, 0u); }
static void add_sb(void)         { add(&fake.SR1, SR1_SB,   SR1_SB); }
static void add_addr(void)       { add(&fake.SR1, SR1_ADDR, SR1_ADDR); }
static void add_txe(void)        { add(&fake.SR1, SR1_TXE,  SR1_TXE); }
static void add_btf(void)        { add(&fake.SR1, SR1_BTF,  SR1_BTF); }
static void add_btf_with(uint8_t byte) {
    add_btf();
    script[n_script - 1].load_dr = true;
    script[n_script - 1].dr = byte;
}
static void add_rxne(uint8_t byte) {
    add(&fake.SR1, SR1_RXNE, SR1_RXNE);
    script[n_script - 1].load_dr = true;
    script[n_script - 1].dr = byte;
}

// the wait with this index times out, and the hardware raises 'flags' in SR1
static void make_wait_fail(size_t index, uint32_t flags) {
    TEST_ASSERT_TRUE(index < n_script);
    script[index].result = false;
    script[index].sr1_set = flags;
}

// a write of 'len' data bytes: 4 + len waits  (BUSY, SB, ADDR, TXE x (len + 1), BTF)
static void script_write(size_t len) {
    add_busy_clear();
    add_sb();
    add_addr();
    for (size_t i = 0; i < len + 1; i++) {
        add_txe();
    }
    add_btf();
}

// the 7 waits every read starts with
#define READ_HEAD_WAITS 7u
static void script_read_head(void) {
    add_busy_clear();   // 0
    add_sb();           // 1
    add_addr();         // 2  DR = addr << 1
    add_txe();          // 3  then DR = reg
    add_btf();          // 4
    add_sb();           // 5  repeated START
    add_addr();         // 6  DR = (addr << 1) | 1
}

// the waits after the head, delivering bytes[0..len-1]
static void script_read_body(size_t len, const uint8_t *bytes) {
    if (len == 1) {
        add_rxne(bytes[0]);
    } else if (len == 2) {
        add_btf_with(bytes[0]);
        add_rxne(bytes[1]);
    } else {
        for (size_t i = 0; i + 3 < len; i++) {
            add_rxne(bytes[i]);
        }
        add_btf_with(bytes[len - 3]);
        add_rxne(bytes[len - 2]);
        add_rxne(bytes[len - 1]);
    }
}

static void script_read(size_t len, const uint8_t *bytes) {
    script_read_head();
    script_read_body(len, bytes);
}

static void expect_script_used_up(void) {
    char msg[96];
    snprintf(msg, sizeof msg, "driver made %zu waits, the script has %zu", n_seen, n_script);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(n_script, n_seen, msg);
}

static void expect_cr1(size_t k, uint32_t high, uint32_t low) {
    char msg[64];
    snprintf(msg, sizeof msg, "CR1 at wait #%zu: bits that must be set", k);
    TEST_ASSERT_BITS_HIGH_MESSAGE(high, snap[k].cr1, msg);
    snprintf(msg, sizeof msg, "CR1 at wait #%zu: bits that must be clear", k);
    TEST_ASSERT_BITS_LOW_MESSAGE(low, snap[k].cr1, msg);
}

static void expect_dr(size_t k, uint8_t want) {
    char msg[48];
    snprintf(msg, sizeof msg, "DR at wait #%zu", k);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(want, (uint8_t)snap[k].dr, msg);
}

#define SENTINEL_BYTE 0xEEu

void setUp(void) {
    fake = (I2C_TypeDef){0};
    bus = (I2c_t){ .inner = &fake };
    memset(script, 0, sizeof script);
    memset(snap, 0, sizeof snap);
    n_script = 0;
    n_seen = 0;
}
void tearDown(void) {}

/* ---------------------------------------------------------------- */
/* i2c_init                                                          */
/* ---------------------------------------------------------------- */

void test_init_45mhz_100khz_programs_freq_ccr_trise_and_pe(void) {
    I2C_Config cfg = { .scl_hz = 100000u };
    I2c_t b = {0};

    TEST_ASSERT_EQUAL_INT(I2C_OK, i2c_init(&b, &fake, &cfg, 45000000u));

    TEST_ASSERT_EQUAL_HEX32(45u,       fake.CR2 & 0x3Fu);       // FREQ
    TEST_ASSERT_EQUAL_HEX32(0x00E1u,   fake.CCR & 0xCFFFu);     // standard mode, CCR = 225
    TEST_ASSERT_EQUAL_HEX32(46u,       fake.TRISE & 0x3Fu);
    TEST_ASSERT_BITS_HIGH(CR1_PE, fake.CR1);
    TEST_ASSERT_TRUE(b.inner == &fake);
}

void test_init_45mhz_400khz_sets_the_fast_mode_bit(void) {
    I2C_Config cfg = { .scl_hz = 400000u };
    I2c_t b = {0};

    TEST_ASSERT_EQUAL_INT(I2C_OK, i2c_init(&b, &fake, &cfg, 45000000u));

    TEST_ASSERT_EQUAL_HEX32(0x8026u, fake.CCR & 0xCFFFu);       // F/S = 1, DUTY = 0, CCR = 38
    TEST_ASSERT_EQUAL_HEX32(14u,     fake.TRISE & 0x3Fu);
}

void test_init_replaces_the_old_freq_and_keeps_the_other_cr2_bits(void) {
    I2C_Config cfg = { .scl_hz = 100000u };
    I2c_t b = {0};
    fake.CR2 = 0x1FFFu;                                         // old FREQ = 63, interrupt enables set

    TEST_ASSERT_EQUAL_INT(I2C_OK, i2c_init(&b, &fake, &cfg, 45000000u));

    TEST_ASSERT_EQUAL_HEX32(0x1FEDu, fake.CR2);                 // 0x1FC0 | 45
}

void test_init_replaces_all_six_freq_bits_when_the_new_value_is_smaller(void) {
    I2C_Config cfg = { .scl_hz = 100000u };
    I2c_t b = {0};
    fake.CR2 = 0x1FFFu;                                         // old FREQ = 63

    TEST_ASSERT_EQUAL_INT(I2C_OK, i2c_init(&b, &fake, &cfg, 16000000u));

    TEST_ASSERT_EQUAL_HEX32(0x1FD0u, fake.CR2);                 // 0x1FC0 | 16: bit 5 must be cleared
}

void test_init_replaces_the_old_ccr_including_the_mode_bits(void) {
    I2C_Config cfg = { .scl_hz = 100000u };
    I2c_t b = {0};
    fake.CCR = 0xCFFFu;                                         // fast mode, duty, CCR 0xFFF

    TEST_ASSERT_EQUAL_INT(I2C_OK, i2c_init(&b, &fake, &cfg, 45000000u));

    TEST_ASSERT_EQUAL_HEX32(0x00E1u, fake.CCR & 0xCFFFu);
}

void test_init_replaces_the_old_trise(void) {
    I2C_Config cfg = { .scl_hz = 100000u };
    I2c_t b = {0};
    fake.TRISE = 0x3Fu;

    TEST_ASSERT_EQUAL_INT(I2C_OK, i2c_init(&b, &fake, &cfg, 16000000u));

    TEST_ASSERT_EQUAL_HEX32(17u, fake.TRISE & 0x3Fu);           // 16 MHz + 1; bit 5 must be cleared
}

void test_init_sets_pe_and_keeps_the_other_cr1_bits(void) {
    I2C_Config cfg = { .scl_hz = 100000u };
    I2c_t b = {0};
    fake.CR1 = CR1_ACK;

    TEST_ASSERT_EQUAL_INT(I2C_OK, i2c_init(&b, &fake, &cfg, 45000000u));

    TEST_ASSERT_EQUAL_HEX32(CR1_ACK | CR1_PE, fake.CR1);
}

void test_init_with_null_arguments_returns_arg_and_touches_nothing(void) {
    I2C_Config cfg = { .scl_hz = 100000u };
    I2c_t b = {0};
    I2C_TypeDef zero = {0};

    TEST_ASSERT_EQUAL_INT(I2C_ERR_ARG, i2c_init(nullptr, &fake, &cfg, 45000000u));
    TEST_ASSERT_EQUAL_INT(I2C_ERR_ARG, i2c_init(&b, nullptr, &cfg, 45000000u));
    TEST_ASSERT_EQUAL_INT(I2C_ERR_ARG, i2c_init(&b, &fake, nullptr, 45000000u));

    TEST_ASSERT_EQUAL_MEMORY(&zero, &fake, sizeof fake);
    TEST_ASSERT_NULL(b.inner);
}

void test_init_with_a_bad_clock_returns_config_and_touches_nothing(void) {
    I2C_Config cfg = { .scl_hz = 100000u };
    I2c_t b = {0};
    I2C_TypeDef zero = {0};

    TEST_ASSERT_EQUAL_INT(I2C_ERR_CONFIG, i2c_init(&b, &fake, &cfg, 45000001u));   // not a whole MHz

    TEST_ASSERT_EQUAL_MEMORY(&zero, &fake, sizeof fake);
    TEST_ASSERT_NULL(b.inner);
}

void test_init_with_a_bad_speed_returns_config(void) {
    I2C_Config cfg = { .scl_hz = 500000u };
    I2c_t b = {0};

    TEST_ASSERT_EQUAL_INT(I2C_ERR_CONFIG, i2c_init(&b, &fake, &cfg, 45000000u));
}

/* ---------------------------------------------------------------- */
/* i2c_write_reg                                                     */
/* ---------------------------------------------------------------- */

void test_write_two_bytes_follows_the_sequence_and_sends_the_right_bytes(void) {
    static const uint8_t data[] = { 0x11u, 0x22u };
    script_write(2);

    TEST_ASSERT_EQUAL_INT(I2C_OK, i2c_write_reg(&bus, SLAVE, 0x6Bu, data, 2));

    expect_script_used_up();
    expect_cr1(1, CR1_START, 0u);           // START is set when the driver waits for SB
    expect_dr(2, SLAVE_W);                  // address with the write bit
    expect_dr(3, 0x6Bu);                    // register, written right after ADDR was cleared
    expect_dr(4, 0x11u);                    // data[0]
    expect_dr(5, 0x22u);                    // data[1]
    expect_dr(6, 0x22u);                    // still the last byte while waiting for BTF
    expect_cr1(6, 0u, CR1_STOP);            // not stopped before the last byte left
    TEST_ASSERT_BITS_HIGH(CR1_STOP, fake.CR1);
}

void test_write_one_byte_wakes_the_mpu6050(void) {
    static const uint8_t data[] = { 0x00u };
    script_write(1);

    TEST_ASSERT_EQUAL_INT(I2C_OK, i2c_write_reg(&bus, SLAVE, 0x6Bu, data, 1));

    expect_script_used_up();
    expect_dr(3, 0x6Bu);
    expect_dr(4, 0x00u);
    TEST_ASSERT_BITS_HIGH(CR1_STOP, fake.CR1);
}

void test_write_zero_bytes_sends_only_the_register_and_data_may_be_null(void) {
    script_write(0);

    TEST_ASSERT_EQUAL_INT(I2C_OK, i2c_write_reg(&bus, SLAVE, REG, nullptr, 0));

    expect_script_used_up();
    expect_dr(3, REG);                      // the register byte, written right after ADDR
    TEST_ASSERT_BITS_HIGH(CR1_STOP, fake.CR1);
}

void test_write_address_0x7f_is_accepted_and_shifted(void) {
    script_write(0);

    TEST_ASSERT_EQUAL_INT(I2C_OK, i2c_write_reg(&bus, 0x7Fu, REG, nullptr, 0));

    expect_dr(2, 0xFEu);
}

void test_write_bad_arguments_return_arg_and_do_nothing(void) {
    static const uint8_t data[] = { 0x01u };
    I2c_t uninitialised = {0};
    I2C_TypeDef zero = {0};

    TEST_ASSERT_EQUAL_INT(I2C_ERR_ARG, i2c_write_reg(nullptr, SLAVE, REG, data, 1));
    TEST_ASSERT_EQUAL_INT(I2C_ERR_ARG, i2c_write_reg(&uninitialised, SLAVE, REG, data, 1));
    TEST_ASSERT_EQUAL_INT(I2C_ERR_ARG, i2c_write_reg(&bus, 0x80u, REG, data, 1));
    TEST_ASSERT_EQUAL_INT(I2C_ERR_ARG, i2c_write_reg(&bus, SLAVE, REG, nullptr, 1));

    expect_script_used_up();                // n_script is 0: no wait was made
    TEST_ASSERT_EQUAL_MEMORY(&zero, &fake, sizeof fake);
}

void test_write_when_the_bus_is_stuck_busy_returns_busy_and_starts_nothing(void) {
    script_write(1);
    make_wait_fail(0, 0u);

    TEST_ASSERT_EQUAL_INT(I2C_ERR_BUSY, i2c_write_reg(&bus, SLAVE, REG, (const uint8_t[]){1u}, 1));

    TEST_ASSERT_EQUAL_UINT(1u, n_seen);     // nothing after the BUSY wait
    TEST_ASSERT_EQUAL_HEX32(0u, fake.CR1);  // no START, no STOP
}

void test_write_timeout_at_every_later_wait_returns_timeout_and_stops_the_bus(void) {
    size_t total = 4u + 1u + 1u;            // len 1: BUSY, SB, ADDR, TXE, TXE, BTF
    for (size_t k = 1; k < total; k++) {
        setUp();
        script_write(1);
        make_wait_fail(k, 0u);

        TEST_ASSERT_EQUAL_INT_MESSAGE(I2C_ERR_TIMEOUT,
                                      i2c_write_reg(&bus, SLAVE, REG, (const uint8_t[]){1u}, 1),
                                      "wrong status");
        TEST_ASSERT_EQUAL_UINT_MESSAGE(k + 1u, n_seen, "driver kept waiting after the failure");
        TEST_ASSERT_BITS_HIGH_MESSAGE(CR1_STOP, fake.CR1, "bus not released");
    }
}

void test_write_nack_on_the_address_returns_nack_clears_af_and_stops(void) {
    script_write(1);
    make_wait_fail(2, SR1_AF);              // nobody answered to 0x68

    TEST_ASSERT_EQUAL_INT(I2C_ERR_NACK, i2c_write_reg(&bus, SLAVE, REG, (const uint8_t[]){1u}, 1));

    TEST_ASSERT_EQUAL_UINT(3u, n_seen);
    TEST_ASSERT_BITS_LOW_MESSAGE(SR1_AF, fake.SR1, "AF must be cleared");
    TEST_ASSERT_BITS_HIGH(CR1_STOP, fake.CR1);
}

void test_write_nack_on_a_data_byte_returns_nack(void) {
    script_write(2);
    make_wait_fail(6, SR1_AF);              // the BTF wait: the slave refused a data byte

    TEST_ASSERT_EQUAL_INT(I2C_ERR_NACK,
                          i2c_write_reg(&bus, SLAVE, REG, (const uint8_t[]){1u, 2u}, 2));

    TEST_ASSERT_BITS_LOW(SR1_AF, fake.SR1);
    TEST_ASSERT_BITS_HIGH(CR1_STOP, fake.CR1);
}

void test_write_bus_error_returns_bus_and_clears_berr(void) {
    script_write(1);
    make_wait_fail(1, SR1_BERR);

    TEST_ASSERT_EQUAL_INT(I2C_ERR_BUS, i2c_write_reg(&bus, SLAVE, REG, (const uint8_t[]){1u}, 1));

    TEST_ASSERT_BITS_LOW(SR1_BERR, fake.SR1);
    TEST_ASSERT_BITS_HIGH(CR1_STOP, fake.CR1);
}

void test_write_arbitration_lost_returns_arbitration_and_clears_arlo(void) {
    script_write(1);
    make_wait_fail(1, SR1_ARLO);

    TEST_ASSERT_EQUAL_INT(I2C_ERR_ARBITRATION, i2c_write_reg(&bus, SLAVE, REG, (const uint8_t[]){1u}, 1));

    TEST_ASSERT_BITS_LOW(SR1_ARLO, fake.SR1);
}

/* ---------------------------------------------------------------- */
/* i2c_read_regs                                                     */
/* ---------------------------------------------------------------- */

void test_read_one_byte_who_am_i(void) {
    static const uint8_t slave_bytes[] = { 0x68u };
    uint8_t buf[1] = { SENTINEL_BYTE };
    script_read(1, slave_bytes);

    TEST_ASSERT_EQUAL_INT(I2C_OK, i2c_read_regs(&bus, SLAVE, REG, buf, 1));

    expect_script_used_up();
    TEST_ASSERT_EQUAL_HEX8(0x68u, buf[0]);
    expect_cr1(1, CR1_START, 0u);
    expect_dr(2, SLAVE_W);                  // address, write: to send the register
    expect_dr(4, REG);                      // the register byte left before the restart
    expect_dr(6, SLAVE_R);                  // address, read
    expect_cr1(6, CR1_ACK, CR1_POS);        // ACK on, POS off while waiting for ADDR
    expect_cr1(7, CR1_STOP, CR1_ACK);       // len 1: ACK off and STOP set before the byte arrives
}

void test_read_two_bytes_sets_pos_and_ack_before_addr_and_clears_ack_after(void) {
    static const uint8_t slave_bytes[] = { 0xAAu, 0xBBu };
    uint8_t buf[2] = { SENTINEL_BYTE, SENTINEL_BYTE };
    script_read(2, slave_bytes);

    TEST_ASSERT_EQUAL_INT(I2C_OK, i2c_read_regs(&bus, SLAVE, REG, buf, 2));

    expect_script_used_up();
    TEST_ASSERT_EQUAL_HEX8(0xAAu, buf[0]);
    TEST_ASSERT_EQUAL_HEX8(0xBBu, buf[1]);
    expect_cr1(6, CR1_POS | CR1_ACK, 0u);   // both set while waiting for ADDR
    expect_cr1(7, CR1_POS, CR1_ACK | CR1_STOP);   // BTF wait: ACK already cleared, POS still on, no STOP yet
    expect_cr1(8, CR1_STOP, CR1_ACK);       // STOP set before the last byte is read
}

void test_read_three_bytes(void) {
    static const uint8_t slave_bytes[] = { 0x01u, 0x02u, 0x03u };
    uint8_t buf[3] = { SENTINEL_BYTE, SENTINEL_BYTE, SENTINEL_BYTE };
    script_read(3, slave_bytes);

    TEST_ASSERT_EQUAL_INT(I2C_OK, i2c_read_regs(&bus, SLAVE, REG, buf, 3));

    expect_script_used_up();
    TEST_ASSERT_EQUAL_HEX8_ARRAY(slave_bytes, buf, 3);
    expect_cr1(6, CR1_ACK, CR1_POS);
    expect_cr1(7, CR1_ACK, CR1_STOP);       // BTF wait: still acknowledging, no STOP
    expect_cr1(8, CR1_STOP, CR1_ACK);       // after BTF: ACK off, STOP on
}

void test_read_five_bytes_clears_ack_only_when_three_are_left(void) {
    static const uint8_t slave_bytes[] = { 0x10u, 0x11u, 0x12u, 0x13u, 0x14u };
    uint8_t buf[5];
    memset(buf, SENTINEL_BYTE, sizeof buf);
    script_read(5, slave_bytes);

    TEST_ASSERT_EQUAL_INT(I2C_OK, i2c_read_regs(&bus, SLAVE, REG, buf, 5));

    expect_script_used_up();
    TEST_ASSERT_EQUAL_HEX8_ARRAY(slave_bytes, buf, 5);
    for (size_t k = 7; k <= 9; k++) {       // RXNE, RXNE, BTF
        expect_cr1(k, CR1_ACK, CR1_STOP);
    }
    expect_cr1(10, CR1_STOP, CR1_ACK);
    expect_cr1(11, CR1_STOP, CR1_ACK);
}

void test_read_every_length_from_3_to_12_returns_the_bytes_in_order(void) {
    for (size_t len = 3; len <= 12; len++) {
        setUp();
        uint8_t slave_bytes[12];
        uint8_t buf[13];                    // one spare byte to catch a write past the end
        for (size_t i = 0; i < len; i++) {
            slave_bytes[i] = (uint8_t)(0x40u + i);
        }
        memset(buf, SENTINEL_BYTE, sizeof buf);
        script_read(len, slave_bytes);

        TEST_ASSERT_EQUAL_INT_MESSAGE(I2C_OK, i2c_read_regs(&bus, SLAVE, REG, buf, len), "status");

        expect_script_used_up();
        TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(slave_bytes, buf, len, "bytes");
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(SENTINEL_BYTE, buf[len], "wrote past the end of the buffer");

        size_t btf = READ_HEAD_WAITS + len - 3u;
        for (size_t k = READ_HEAD_WAITS; k <= btf; k++) {
            expect_cr1(k, CR1_ACK, CR1_STOP);
        }
        for (size_t k = btf + 1u; k < n_script; k++) {
            expect_cr1(k, CR1_STOP, CR1_ACK);
        }
    }
}

void test_read_leaves_ack_set_and_pos_clear_for_every_length(void) {
    for (size_t len = 1; len <= 6; len++) {
        setUp();
        uint8_t slave_bytes[6] = {1, 2, 3, 4, 5, 6};
        uint8_t buf[6];
        script_read(len, slave_bytes);

        TEST_ASSERT_EQUAL_INT(I2C_OK, i2c_read_regs(&bus, SLAVE, REG, buf, len));

        TEST_ASSERT_BITS_HIGH_MESSAGE(CR1_ACK, fake.CR1, "ACK must be on for the next transfer");
        TEST_ASSERT_BITS_LOW_MESSAGE(CR1_POS, fake.CR1, "POS must be off for the next transfer");
        TEST_ASSERT_BITS_HIGH_MESSAGE(CR1_STOP, fake.CR1, "the transfer must end with STOP");
    }
}

void test_read_bad_arguments_return_arg_and_do_nothing(void) {
    uint8_t buf[2];
    I2c_t uninitialised = {0};
    I2C_TypeDef zero = {0};

    TEST_ASSERT_EQUAL_INT(I2C_ERR_ARG, i2c_read_regs(nullptr, SLAVE, REG, buf, 2));
    TEST_ASSERT_EQUAL_INT(I2C_ERR_ARG, i2c_read_regs(&uninitialised, SLAVE, REG, buf, 2));
    TEST_ASSERT_EQUAL_INT(I2C_ERR_ARG, i2c_read_regs(&bus, 0x80u, REG, buf, 2));
    TEST_ASSERT_EQUAL_INT(I2C_ERR_ARG, i2c_read_regs(&bus, SLAVE, REG, nullptr, 2));
    TEST_ASSERT_EQUAL_INT(I2C_ERR_ARG, i2c_read_regs(&bus, SLAVE, REG, buf, 0));

    expect_script_used_up();
    TEST_ASSERT_EQUAL_MEMORY(&zero, &fake, sizeof fake);
}

void test_read_when_the_bus_is_stuck_busy_returns_busy_and_starts_nothing(void) {
    uint8_t buf[1] = { SENTINEL_BYTE };
    static const uint8_t slave_bytes[] = { 0x68u };
    script_read(1, slave_bytes);
    make_wait_fail(0, 0u);

    TEST_ASSERT_EQUAL_INT(I2C_ERR_BUSY, i2c_read_regs(&bus, SLAVE, REG, buf, 1));

    TEST_ASSERT_EQUAL_UINT(1u, n_seen);
    TEST_ASSERT_EQUAL_HEX32(0u, fake.CR1);
    TEST_ASSERT_EQUAL_HEX8(SENTINEL_BYTE, buf[0]);
}

void test_read_timeout_at_every_later_wait_returns_timeout_and_releases_the_bus(void) {
    static const uint8_t slave_bytes[] = { 1u, 2u, 3u, 4u, 5u };
    static const size_t lens[] = { 1u, 2u, 3u, 5u };

    for (size_t l = 0; l < sizeof lens / sizeof lens[0]; l++) {
        size_t total = READ_HEAD_WAITS + lens[l];      // the body has one wait per byte
        for (size_t k = 1; k < total; k++) {
            setUp();
            uint8_t buf[5];
            script_read(lens[l], slave_bytes);
            TEST_ASSERT_EQUAL_UINT_MESSAGE(total, n_script, "bad test arithmetic");
            make_wait_fail(k, 0u);

            TEST_ASSERT_EQUAL_INT_MESSAGE(I2C_ERR_TIMEOUT, i2c_read_regs(&bus, SLAVE, REG, buf, lens[l]),
                                          "wrong status");
            TEST_ASSERT_EQUAL_UINT_MESSAGE(k + 1u, n_seen, "driver kept waiting after the failure");
            TEST_ASSERT_BITS_HIGH_MESSAGE(CR1_STOP, fake.CR1, "bus not released");
            TEST_ASSERT_BITS_HIGH_MESSAGE(CR1_ACK, fake.CR1, "ACK must be restored");
            TEST_ASSERT_BITS_LOW_MESSAGE(CR1_POS, fake.CR1, "POS must be restored");
        }
    }
}

void test_read_nack_on_the_write_address_returns_nack(void) {
    static const uint8_t slave_bytes[] = { 0x68u };
    uint8_t buf[1];
    script_read(1, slave_bytes);
    make_wait_fail(2, SR1_AF);

    TEST_ASSERT_EQUAL_INT(I2C_ERR_NACK, i2c_read_regs(&bus, SLAVE, REG, buf, 1));

    TEST_ASSERT_EQUAL_UINT(3u, n_seen);
    TEST_ASSERT_BITS_LOW(SR1_AF, fake.SR1);
    TEST_ASSERT_BITS_HIGH(CR1_STOP, fake.CR1);
}

void test_read_nack_on_the_read_address_restores_ack_and_pos(void) {
    static const uint8_t slave_bytes[] = { 1u, 2u };
    uint8_t buf[2];
    script_read(2, slave_bytes);
    make_wait_fail(6, SR1_AF);              // POS and ACK are already set at this point

    TEST_ASSERT_EQUAL_INT(I2C_ERR_NACK, i2c_read_regs(&bus, SLAVE, REG, buf, 2));

    TEST_ASSERT_BITS_LOW(SR1_AF, fake.SR1);
    TEST_ASSERT_BITS_HIGH(CR1_STOP | CR1_ACK, fake.CR1);
    TEST_ASSERT_BITS_LOW(CR1_POS, fake.CR1);
}

void test_read_bus_error_and_arbitration_lost_are_reported(void) {
    static const uint8_t slave_bytes[] = { 1u, 2u, 3u };
    uint8_t buf[3];

    script_read(3, slave_bytes);
    make_wait_fail(8, SR1_BERR);
    TEST_ASSERT_EQUAL_INT(I2C_ERR_BUS, i2c_read_regs(&bus, SLAVE, REG, buf, 3));
    TEST_ASSERT_BITS_LOW(SR1_BERR, fake.SR1);

    setUp();
    script_read(3, slave_bytes);
    make_wait_fail(5, SR1_ARLO);
    TEST_ASSERT_EQUAL_INT(I2C_ERR_ARBITRATION, i2c_read_regs(&bus, SLAVE, REG, buf, 3));
    TEST_ASSERT_BITS_LOW(SR1_ARLO, fake.SR1);
}

/* ---------------------------------------------------------------- */

int main(void) {
    UNITY_BEGIN();

    RUN_TEST(test_init_45mhz_100khz_programs_freq_ccr_trise_and_pe);
    RUN_TEST(test_init_45mhz_400khz_sets_the_fast_mode_bit);
    RUN_TEST(test_init_replaces_the_old_freq_and_keeps_the_other_cr2_bits);
    RUN_TEST(test_init_replaces_all_six_freq_bits_when_the_new_value_is_smaller);
    RUN_TEST(test_init_replaces_the_old_ccr_including_the_mode_bits);
    RUN_TEST(test_init_replaces_the_old_trise);
    RUN_TEST(test_init_sets_pe_and_keeps_the_other_cr1_bits);
    RUN_TEST(test_init_with_null_arguments_returns_arg_and_touches_nothing);
    RUN_TEST(test_init_with_a_bad_clock_returns_config_and_touches_nothing);
    RUN_TEST(test_init_with_a_bad_speed_returns_config);

    RUN_TEST(test_write_two_bytes_follows_the_sequence_and_sends_the_right_bytes);
    RUN_TEST(test_write_one_byte_wakes_the_mpu6050);
    RUN_TEST(test_write_zero_bytes_sends_only_the_register_and_data_may_be_null);
    RUN_TEST(test_write_address_0x7f_is_accepted_and_shifted);
    RUN_TEST(test_write_bad_arguments_return_arg_and_do_nothing);
    RUN_TEST(test_write_when_the_bus_is_stuck_busy_returns_busy_and_starts_nothing);
    RUN_TEST(test_write_timeout_at_every_later_wait_returns_timeout_and_stops_the_bus);
    RUN_TEST(test_write_nack_on_the_address_returns_nack_clears_af_and_stops);
    RUN_TEST(test_write_nack_on_a_data_byte_returns_nack);
    RUN_TEST(test_write_bus_error_returns_bus_and_clears_berr);
    RUN_TEST(test_write_arbitration_lost_returns_arbitration_and_clears_arlo);

    RUN_TEST(test_read_one_byte_who_am_i);
    RUN_TEST(test_read_two_bytes_sets_pos_and_ack_before_addr_and_clears_ack_after);
    RUN_TEST(test_read_three_bytes);
    RUN_TEST(test_read_five_bytes_clears_ack_only_when_three_are_left);
    RUN_TEST(test_read_every_length_from_3_to_12_returns_the_bytes_in_order);
    RUN_TEST(test_read_leaves_ack_set_and_pos_clear_for_every_length);
    RUN_TEST(test_read_bad_arguments_return_arg_and_do_nothing);
    RUN_TEST(test_read_when_the_bus_is_stuck_busy_returns_busy_and_starts_nothing);
    RUN_TEST(test_read_timeout_at_every_later_wait_returns_timeout_and_releases_the_bus);
    RUN_TEST(test_read_nack_on_the_write_address_returns_nack);
    RUN_TEST(test_read_nack_on_the_read_address_restores_ack_and_pos);
    RUN_TEST(test_read_bus_error_and_arbitration_lost_are_reported);

    return UNITY_END();
}
