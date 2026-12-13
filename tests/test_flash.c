#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "unity.h"
#include "stm32f4xx.h"
#include "flash.h"

// ---------------------------------------------------------------------------
// The flash driver is tested against a fake register block and a fake memory array.
//
// A plain struct cannot behave like hardware, so the test plays the hardware's part from
// inside __wrap_common_wait_for(), which the driver calls every time it waits for BSY:
//   - it takes a SNAPSHOT of CR / SR and of how many memory words were written so far,
//     so the test can see what the driver had set at that moment;
//   - it then REPLACES SR with the state the "hardware" would present (error flags raised
//     on request), and can make the wait time out.
// The fake CR starts with LOCK clear, standing for "the key sequence unlocked it".
// ---------------------------------------------------------------------------

#define ERASED 0xFFFFFFFFu
#define MEM_WORDS 16u
#define MAX_WAITS 64u

#define KEY2 0xCDEF89ABu
#define KEYR_UNTOUCHED 0xA5A5A5A5u

#define ALL_ERRORS (FLASH_SR_OPERR_Msk | FLASH_SR_WRPERR_Msk | FLASH_SR_PGAERR_Msk | \
                    FLASH_SR_PGPERR_Msk | FLASH_SR_PGSERR_Msk)
#define ALL_FLAGS (ALL_ERRORS | FLASH_SR_EOP_Msk | FLASH_SR_RDERR_Msk)
#define PSIZE_X32 (0x2u << FLASH_CR_PSIZE_Pos)

static FLASH_TypeDef fake;
static volatile uint32_t mem[MEM_WORDS];
static Flash_t flash;
static Flash_Region_t region;       // the fake memory array: the first sizeof mem bytes of the flash

#define CHIP_SIZE (512u * 1024u)    // the size the driver is told, so the real sectors fit in it
#define KIB 1024u

// where each sector of the STM32F446 starts, and the end of the flash: the test's own copy
// of the table, so a wrong table in the driver is noticed
static const uint32_t SECTOR_START[9] = {
    0u, 16u * KIB, 32u * KIB, 48u * KIB, 64u * KIB, 128u * KIB, 256u * KIB, 384u * KIB, 512u * KIB
};

typedef struct {
    const volatile uint32_t *reg;
    uint32_t mask;
    uint32_t value;
    uint32_t cr;
    uint32_t sr;
    size_t written;   // memory words that no longer hold the erased value
} Snapshot;

static Snapshot snap[MAX_WAITS];
static size_t waits;

// what the "hardware" does
static int fail_at_wait;            // this wait (0-based) times out; -1 = never
static int fail_when_written;       // the first wait that sees >= this many words written times out
static int raise_when_written;      // from the first wait that sees >= this many words, SR shows raise_flags
static int raise_from_wait;         // from this wait on, SR shows raise_flags
static uint32_t raise_flags;
static bool keys_unlock;            // the chip accepts a key sequence: LOCK is cleared once KEY2 was written

static size_t words_written(void) {
    size_t n = 0u;

    for (size_t i = 0u; i < MEM_WORDS; i++) {
        if (mem[i] != ERASED) {
            n++;
        }
    }

    return n;
}

bool __wrap_common_wait_for(const volatile uint32_t *reg, uint32_t mask, uint32_t value, uint32_t countdown) {
    (void)countdown;

    TEST_ASSERT_TRUE_MESSAGE(waits < MAX_WAITS, "the driver is waiting in a runaway loop");

    // a real chip clears LOCK when it sees KEY1 and KEY2; the fake only does it when asked, so
    // that the tests of a refused unlock keep their locked flash
    if (keys_unlock && fake.KEYR == KEY2) {
        fake.CR &= ~(uint32_t)FLASH_CR_LOCK_Msk;
    }

    const size_t written = words_written();
    const size_t index = waits++;

    snap[index] = (Snapshot){.reg = reg, .mask = mask, .value = value,
                             .cr = fake.CR, .sr = fake.SR, .written = written};

    fake.SR = 0u;

    if ((raise_when_written >= 0 && written >= (size_t)raise_when_written) ||
        (raise_from_wait >= 0 && index >= (size_t)raise_from_wait)) {
        fake.SR = raise_flags;
    }

    if ((int)index == fail_at_wait) {
        fake.SR |= FLASH_SR_BSY_Msk;
        return false;
    }

    if (fail_when_written >= 0 && written >= (size_t)fail_when_written) {
        fail_when_written = -1;
        fake.SR |= FLASH_SR_BSY_Msk;
        return false;
    }

    return true;
}

void setUp(void) {
    memset(&fake, 0, sizeof fake);
    fake.KEYR = KEYR_UNTOUCHED;

    for (size_t i = 0u; i < MEM_WORDS; i++) {
        mem[i] = ERASED;
    }

    waits = 0u;
    fail_at_wait = -1;
    fail_when_written = -1;
    raise_when_written = -1;
    raise_from_wait = -1;
    raise_flags = 0u;
    keys_unlock = false;
    memset(snap, 0, sizeof snap);

    const Flash_Config config = {.memory = mem, .size = CHIP_SIZE};
    TEST_ASSERT_EQUAL(FLASH_OK, flash_init(&fake, config, &flash));
    TEST_ASSERT_EQUAL(FLASH_OK, flash_region_init(&flash, 0u, sizeof mem, &region));
}

void tearDown(void) {}

// 4 words, little-endian: 0x44332211 0x88776655 0xCCBBAA99 0x01F0EEDD
static const uint8_t data[16] = {
    0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88,
    0x99, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xF0, 0x01,
};
static const uint32_t word[4] = {0x44332211u, 0x88776655u, 0xCCBBAA99u, 0x01F0EEDDu};

static FLASH_STATUS program_status(const Flash_t *f, uint32_t offset, const uint8_t *d, size_t len) {
    const Flash_Result_t result = flash_region_program(f, &region, offset, d, len);

    return result.status;
}

static FLASH_STATUS verify_status(const Flash_t *f, uint32_t offset, const uint8_t *d, size_t len) {
    const Flash_Result_t result = flash_region_verify(f, &region, offset, d, len);

    return result.status;
}

// erases exactly this sector, as a region of its own
static FLASH_STATUS erase_sector_status(const Flash_t *f, uint8_t sector) {
    TEST_ASSERT_TRUE(sector < 8u);

    const Flash_Region_t one = {
        .flash_offset = SECTOR_START[sector], .size = SECTOR_START[sector + 1u] - SECTOR_START[sector]
    };
    const Flash_Result_t result = flash_region_erase(f, &one);

    return result.status;
}

static void assert_nothing_touched(void) {
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)waits);
    TEST_ASSERT_EQUAL_HEX32(KEYR_UNTOUCHED, fake.KEYR);
    TEST_ASSERT_EQUAL_HEX32(0u, fake.CR);
    TEST_ASSERT_EQUAL_HEX32(0u, fake.SR);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)words_written());
}

static void assert_locked_and_idle(void) {
    TEST_ASSERT_BITS_HIGH(FLASH_CR_LOCK_Msk, fake.CR);
    TEST_ASSERT_BITS_LOW(FLASH_CR_PG_Msk | FLASH_CR_SER_Msk | FLASH_CR_SNB_Msk | FLASH_CR_PSIZE_Msk, fake.CR);
}

// ---- flash_init -------------------------------------------------------------

static void test_init_stores_the_handle(void) {
    Flash_t f;
    const Flash_Config config = {.memory = mem, .size = 32u};

    TEST_ASSERT_EQUAL(FLASH_OK, flash_init(&fake, config, &f));
    TEST_ASSERT_TRUE(f.inner == &fake);
    TEST_ASSERT_TRUE(f.memory == mem);
    TEST_ASSERT_EQUAL_UINT32(32u, (uint32_t)f.size);
}

static void test_init_null_arguments(void) {
    Flash_t f = {0};
    const Flash_Config good = {.memory = mem, .size = 32u};
    const Flash_Config no_memory = {.memory = nullptr, .size = 32u};

    TEST_ASSERT_EQUAL(FLASH_ERR_NULL, flash_init(nullptr, good, &f));
    TEST_ASSERT_EQUAL(FLASH_ERR_NULL, flash_init(&fake, no_memory, &f));
    TEST_ASSERT_EQUAL(FLASH_ERR_NULL, flash_init(&fake, good, nullptr));
    TEST_ASSERT_NULL(f.inner);
}

static void test_init_bad_sizes_and_out_untouched(void) {
    const size_t bad[] = {0u, 1u, 2u, 3u, 6u, 31u, 33u};

    for (size_t i = 0u; i < sizeof bad / sizeof bad[0]; i++) {
        Flash_t f = {.inner = nullptr, .memory = nullptr, .size = 777u};
        const Flash_Config config = {.memory = mem, .size = bad[i]};

        TEST_ASSERT_EQUAL(FLASH_ERR_RANGE, flash_init(&fake, config, &f));
        TEST_ASSERT_EQUAL_UINT32(777u, (uint32_t)f.size);
        TEST_ASSERT_NULL(f.memory);
    }
}

// ---- unlock / lock / error flags --------------------------------------------

static void test_unlock_writes_the_keys_and_reports_success(void) {
    TEST_ASSERT_EQUAL(FLASH_OK, flash_unlock(&flash));
    TEST_ASSERT_EQUAL_HEX32(KEY2, fake.KEYR);   // the second key was the last write
}

static void test_unlock_that_leaves_the_lock_set_is_reported(void) {
    fake.CR = FLASH_CR_LOCK_Msk;                // the hardware would have cleared this

    TEST_ASSERT_EQUAL(FLASH_ERR_LOCKED, flash_unlock(&flash));
}

static void test_lock_sets_only_the_lock_bit(void) {
    fake.CR = FLASH_CR_PG_Msk | PSIZE_X32;

    TEST_ASSERT_EQUAL(FLASH_OK, flash_lock(&flash));
    TEST_ASSERT_EQUAL_HEX32(FLASH_CR_LOCK_Msk | FLASH_CR_PG_Msk | PSIZE_X32, fake.CR);
}

static void test_lock_unlock_null_handle(void) {
    Flash_t empty = {0};

    TEST_ASSERT_EQUAL(FLASH_ERR_NULL, flash_unlock(nullptr));
    TEST_ASSERT_EQUAL(FLASH_ERR_NULL, flash_unlock(&empty));
    TEST_ASSERT_EQUAL(FLASH_ERR_NULL, flash_lock(nullptr));
    TEST_ASSERT_EQUAL(FLASH_ERR_NULL, flash_lock(&empty));
    TEST_ASSERT_EQUAL(FLASH_ERR_NULL, flash_clear_errors(nullptr));
    TEST_ASSERT_EQUAL_HEX32(KEYR_UNTOUCHED, fake.KEYR);
}

static void test_clear_errors_writes_ones_to_the_flags(void) {
    // SR flags are cleared by writing 1; writing 0 would change nothing on the chip
    fake.SR = 0u;

    TEST_ASSERT_EQUAL(FLASH_OK, flash_clear_errors(&flash));
    TEST_ASSERT_BITS_HIGH(ALL_ERRORS, fake.SR);
}

static void test_has_errors_for_each_error_flag(void) {
    const uint32_t flags[] = {FLASH_SR_OPERR_Msk, FLASH_SR_WRPERR_Msk, FLASH_SR_PGAERR_Msk,
                              FLASH_SR_PGPERR_Msk, FLASH_SR_PGSERR_Msk};

    for (size_t i = 0u; i < sizeof flags / sizeof flags[0]; i++) {
        fake.SR = flags[i];
        TEST_ASSERT_TRUE_MESSAGE(flash_has_errors(&flash), "a single error flag must count");
    }
}

static void test_has_errors_ignores_non_errors(void) {
    fake.SR = 0u;
    TEST_ASSERT_FALSE(flash_has_errors(&flash));

    fake.SR = FLASH_SR_EOP_Msk;
    TEST_ASSERT_FALSE(flash_has_errors(&flash));     // end of operation is success

    fake.SR = FLASH_SR_BSY_Msk;
    TEST_ASSERT_FALSE(flash_has_errors(&flash));     // busy is not an error

    fake.SR = FLASH_SR_EOP_Msk | FLASH_SR_BSY_Msk;
    TEST_ASSERT_FALSE(flash_has_errors(&flash));
}

static void test_has_errors_with_several_flags_and_null(void) {
    fake.SR = ALL_ERRORS;
    TEST_ASSERT_TRUE(flash_has_errors(&flash));

    fake.SR = FLASH_SR_PGSERR_Msk | FLASH_SR_EOP_Msk;
    TEST_ASSERT_TRUE(flash_has_errors(&flash));

    TEST_ASSERT_FALSE(flash_has_errors(nullptr));
}

// ---- erasing one sector, as a region of one sector ---------------------------

static void test_erase_null_handle(void) {
    Flash_t empty = {0};

    TEST_ASSERT_EQUAL(FLASH_ERR_NULL, erase_sector_status(nullptr, 4u));
    TEST_ASSERT_EQUAL(FLASH_ERR_NULL, erase_sector_status(&empty, 4u));
    assert_nothing_touched();
}

static void test_erase_every_sector_sets_up_cr_before_starting(void) {
    for (uint8_t sector = 0u; sector < 8u; sector++) {
        setUp();

        TEST_ASSERT_EQUAL(FLASH_OK, erase_sector_status(&flash, sector));
        TEST_ASSERT_EQUAL_UINT32(2u, (uint32_t)waits);

        // the wait that follows STRT: everything the chip needs must be in place
        const uint32_t cr = snap[1].cr;
        TEST_ASSERT_BITS_HIGH(FLASH_CR_SER_Msk | FLASH_CR_STRT_Msk, cr);
        TEST_ASSERT_EQUAL_UINT32(sector, (cr & FLASH_CR_SNB_Msk) >> FLASH_CR_SNB_Pos);
        TEST_ASSERT_EQUAL_HEX32(PSIZE_X32, cr & FLASH_CR_PSIZE_Msk);
        TEST_ASSERT_BITS_LOW(FLASH_CR_LOCK_Msk | FLASH_CR_PG_Msk, cr);   // unlocked while working

        assert_locked_and_idle();
    }
}

static void test_erase_waits_for_an_idle_chip_before_touching_cr(void) {
    TEST_ASSERT_EQUAL(FLASH_OK, erase_sector_status(&flash, 5u));

    TEST_ASSERT_TRUE(snap[0].reg == &fake.SR);
    TEST_ASSERT_EQUAL_HEX32(FLASH_SR_BSY_Msk, snap[0].mask);
    TEST_ASSERT_EQUAL_HEX32(0u, snap[0].value);                 // wait until BSY is CLEAR
    TEST_ASSERT_BITS_LOW(FLASH_CR_SER_Msk | FLASH_CR_STRT_Msk | FLASH_CR_SNB_Msk, snap[0].cr);

    TEST_ASSERT_TRUE(snap[1].reg == &fake.SR);
    TEST_ASSERT_EQUAL_HEX32(0u, snap[1].value);                 // and again after STRT
}

static void test_erase_replaces_stale_sector_bits(void) {
    fake.CR = FLASH_CR_SNB_Msk;                 // whatever was left in the field must not leak in

    TEST_ASSERT_EQUAL(FLASH_OK, erase_sector_status(&flash, 2u));
    TEST_ASSERT_EQUAL_UINT32(2u, (snap[1].cr & FLASH_CR_SNB_Msk) >> FLASH_CR_SNB_Pos);
}

static void test_erase_clears_old_error_flags_before_starting(void) {
    TEST_ASSERT_EQUAL(FLASH_OK, erase_sector_status(&flash, 4u));

    // the driver wrote ones to the flags before STRT (the fake SR then shows the written mask)
    TEST_ASSERT_BITS_HIGH(ALL_ERRORS, snap[1].sr);
}

static void test_erase_does_not_touch_the_memory_array(void) {
    mem[3] = 0x12345678u;

    TEST_ASSERT_EQUAL(FLASH_OK, erase_sector_status(&flash, 4u));
    TEST_ASSERT_EQUAL_HEX32(0x12345678u, mem[3]);   // the chip erases, not the driver
}

static void test_erase_locked_flash_is_reported_and_not_started(void) {
    fake.CR = FLASH_CR_LOCK_Msk;

    TEST_ASSERT_EQUAL(FLASH_ERR_LOCKED, erase_sector_status(&flash, 4u));
    TEST_ASSERT_BITS_LOW(FLASH_CR_SER_Msk | FLASH_CR_STRT_Msk, fake.CR);
    TEST_ASSERT_BITS_HIGH(FLASH_CR_LOCK_Msk, fake.CR);
}

static void test_erase_busy_chip_times_out_without_touching_anything(void) {
    fail_at_wait = 0;

    TEST_ASSERT_EQUAL(FLASH_ERR_TIMEOUT, erase_sector_status(&flash, 4u));
    TEST_ASSERT_EQUAL_UINT32(1u, (uint32_t)waits);
    TEST_ASSERT_EQUAL_HEX32(KEYR_UNTOUCHED, fake.KEYR);
    TEST_ASSERT_BITS_LOW(FLASH_CR_SER_Msk | FLASH_CR_STRT_Msk | FLASH_CR_SNB_Msk, fake.CR);
}

static void test_erase_timeout_after_start_cleans_up_and_locks(void) {
    fail_at_wait = 1;

    TEST_ASSERT_EQUAL(FLASH_ERR_TIMEOUT, erase_sector_status(&flash, 6u));
    assert_locked_and_idle();
}

static void test_erase_error_flag_is_reported_for_each_flag(void) {
    const uint32_t flags[] = {FLASH_SR_OPERR_Msk, FLASH_SR_WRPERR_Msk, FLASH_SR_PGAERR_Msk,
                              FLASH_SR_PGPERR_Msk, FLASH_SR_PGSERR_Msk};

    for (size_t i = 0u; i < sizeof flags / sizeof flags[0]; i++) {
        setUp();
        raise_from_wait = 1;
        raise_flags = flags[i];

        TEST_ASSERT_EQUAL(FLASH_ERR_PROGRAM, erase_sector_status(&flash, 4u));
        assert_locked_and_idle();
        TEST_ASSERT_BITS_HIGH(ALL_ERRORS, fake.SR);     // the flags were cleared (ones written)
    }
}

static void test_erase_end_of_operation_flag_is_not_an_error(void) {
    raise_from_wait = 1;
    raise_flags = FLASH_SR_EOP_Msk;

    TEST_ASSERT_EQUAL(FLASH_OK, erase_sector_status(&flash, 4u));
}

static void test_erase_twice_leaves_no_state_behind(void) {
    TEST_ASSERT_EQUAL(FLASH_OK, erase_sector_status(&flash, 7u));
    fake.CR &= ~(uint32_t)FLASH_CR_LOCK_Msk;                  // the next unlock
    waits = 0u;

    TEST_ASSERT_EQUAL(FLASH_OK, erase_sector_status(&flash, 4u));
    TEST_ASSERT_EQUAL_UINT32(4u, (snap[1].cr & FLASH_CR_SNB_Msk) >> FLASH_CR_SNB_Pos);
}

// ---- programming ------------------------------------------------------------

static void test_program_writes_little_endian_words(void) {
    TEST_ASSERT_EQUAL(FLASH_OK, program_status(&flash, 0u, data, sizeof data));

    for (size_t i = 0u; i < 4u; i++) {
        TEST_ASSERT_EQUAL_HEX32(word[i], mem[i]);
    }

    TEST_ASSERT_EQUAL_HEX32(ERASED, mem[4]);        // nothing past the span
    assert_locked_and_idle();
}

static void test_program_at_an_offset_leaves_neighbours_alone(void) {
    TEST_ASSERT_EQUAL(FLASH_OK, program_status(&flash, 8u, &data[4], 8u));

    TEST_ASSERT_EQUAL_HEX32(ERASED, mem[0]);
    TEST_ASSERT_EQUAL_HEX32(ERASED, mem[1]);
    TEST_ASSERT_EQUAL_HEX32(word[1], mem[2]);       // data[4..7] lands at byte offset 8
    TEST_ASSERT_EQUAL_HEX32(word[2], mem[3]);
    TEST_ASSERT_EQUAL_HEX32(ERASED, mem[4]);
}

static void test_program_is_a_plain_store_not_a_read_modify_write(void) {
    mem[1] = 0x0F0F0F0Fu;                           // not erased, to see what a |= would do
    const uint8_t one_word[4] = {0xF0, 0xF0, 0xF0, 0xF0};

    TEST_ASSERT_EQUAL(FLASH_OK, program_status(&flash, 4u, one_word, 4u));
    TEST_ASSERT_EQUAL_HEX32(0xF0F0F0F0u, mem[1]);
}

static void test_program_last_word_of_the_flash(void) {
    TEST_ASSERT_EQUAL(FLASH_OK, program_status(&flash, (MEM_WORDS - 1u) * 4u, data, 4u));
    TEST_ASSERT_EQUAL_HEX32(word[0], mem[MEM_WORDS - 1u]);
}

static void test_program_whole_flash(void) {
    uint8_t all[MEM_WORDS * 4u];

    for (size_t i = 0u; i < sizeof all; i++) {
        all[i] = (uint8_t)(i + 1u);
    }

    TEST_ASSERT_EQUAL(FLASH_OK, program_status(&flash, 0u, all, sizeof all));
    TEST_ASSERT_EQUAL_HEX32(0x04030201u, mem[0]);
    TEST_ASSERT_EQUAL_HEX32(0x403F3E3Du, mem[MEM_WORDS - 1u]);
}

static void test_program_data_at_an_odd_address(void) {
    uint8_t shifted[17];
    memcpy(&shifted[1], data, sizeof data);

    TEST_ASSERT_EQUAL(FLASH_OK, program_status(&flash, 0u, &shifted[1], 16u));
    TEST_ASSERT_EQUAL_HEX32(word[0], mem[0]);
    TEST_ASSERT_EQUAL_HEX32(word[3], mem[3]);
}

static void test_program_cr_is_set_up_while_words_are_written(void) {
    TEST_ASSERT_EQUAL(FLASH_OK, program_status(&flash, 0u, data, sizeof data));

    for (size_t i = 0u; i < waits; i++) {
        if (snap[i].written > 0u) {
            TEST_ASSERT_BITS_HIGH_MESSAGE(FLASH_CR_PG_Msk, snap[i].cr, "PG must be set while programming");
            TEST_ASSERT_EQUAL_HEX32(PSIZE_X32, snap[i].cr & FLASH_CR_PSIZE_Msk);
            TEST_ASSERT_BITS_LOW(FLASH_CR_LOCK_Msk, snap[i].cr);
        }

        TEST_ASSERT_EQUAL_HEX32(0u, snap[i].value);             // always waiting for BSY clear
        TEST_ASSERT_EQUAL_HEX32(FLASH_SR_BSY_Msk, snap[i].mask);
    }
}

static void test_program_waits_between_words_and_after_the_last(void) {
    TEST_ASSERT_EQUAL(FLASH_OK, program_status(&flash, 0u, data, sizeof data));

    TEST_ASSERT_TRUE(waits >= 2u);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)snap[0].written);

    // never two words written without a wait in between
    for (size_t i = 1u; i < waits; i++) {
        TEST_ASSERT_TRUE_MESSAGE(snap[i].written - snap[i - 1u].written <= 1u,
                                 "two words were written without waiting for BSY");
    }

    // the last wait happens after the last word: PG must not be cleared while the chip is busy
    TEST_ASSERT_EQUAL_UINT32(4u, (uint32_t)snap[waits - 1u].written);
    TEST_ASSERT_BITS_HIGH(FLASH_CR_PG_Msk, snap[waits - 1u].cr);
}

static void test_program_zero_length_touches_nothing(void) {
    TEST_ASSERT_EQUAL(FLASH_OK, program_status(&flash, 0u, data, 0u));
    TEST_ASSERT_EQUAL(FLASH_OK, program_status(&flash, 8u, data, 0u));
    TEST_ASSERT_EQUAL(FLASH_OK, program_status(&flash, sizeof mem, data, 0u));
    assert_nothing_touched();
}

static void test_program_argument_errors_touch_nothing(void) {
    TEST_ASSERT_EQUAL(FLASH_ERR_NULL, program_status(nullptr, 0u, data, 4u));
    TEST_ASSERT_EQUAL(FLASH_ERR_NULL, program_status(&flash, 0u, nullptr, 4u));

    TEST_ASSERT_EQUAL(FLASH_ERR_ALIGN, program_status(&flash, 1u, data, 4u));
    TEST_ASSERT_EQUAL(FLASH_ERR_ALIGN, program_status(&flash, 2u, data, 4u));
    TEST_ASSERT_EQUAL(FLASH_ERR_ALIGN, program_status(&flash, 3u, data, 4u));
    TEST_ASSERT_EQUAL(FLASH_ERR_ALIGN, program_status(&flash, 0u, data, 1u));
    TEST_ASSERT_EQUAL(FLASH_ERR_ALIGN, program_status(&flash, 0u, data, 6u));
    TEST_ASSERT_EQUAL(FLASH_ERR_ALIGN, program_status(&flash, 0u, data, 7u));

    assert_nothing_touched();
}

static void test_program_range_errors_touch_nothing(void) {
    const size_t size = sizeof mem;

    TEST_ASSERT_EQUAL(FLASH_ERR_RANGE, program_status(&flash, 0u, data, size + 4u));
    TEST_ASSERT_EQUAL(FLASH_ERR_RANGE, program_status(&flash, 4u, data, size));            // offset + len > size
    TEST_ASSERT_EQUAL(FLASH_ERR_RANGE, program_status(&flash, (uint32_t)size, data, 4u));  // starts at the end
    TEST_ASSERT_EQUAL(FLASH_ERR_RANGE, program_status(&flash, (uint32_t)size + 4u, data, 4u));
    TEST_ASSERT_EQUAL(FLASH_ERR_RANGE, program_status(&flash, (uint32_t)size - 4u, data, 8u));
    TEST_ASSERT_EQUAL(FLASH_ERR_RANGE, program_status(&flash, 0xFFFFFFFCu, data, 8u));     // offset + len wraps
    TEST_ASSERT_EQUAL(FLASH_ERR_RANGE, program_status(&flash, 8u, data, SIZE_MAX - 3u));   // so does len

    assert_nothing_touched();
}

static void test_program_locked_flash_is_reported_and_nothing_is_written(void) {
    fake.CR = FLASH_CR_LOCK_Msk;

    TEST_ASSERT_EQUAL(FLASH_ERR_LOCKED, program_status(&flash, 0u, data, sizeof data));
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)words_written());
    TEST_ASSERT_BITS_LOW(FLASH_CR_PG_Msk, fake.CR);
}

static void test_program_stalled_chip_stops_cleans_up_and_locks(void) {
    for (int stalled_after = 0; stalled_after <= 4; stalled_after++) {
        setUp();
        fail_when_written = stalled_after;

        TEST_ASSERT_EQUAL_MESSAGE(FLASH_ERR_TIMEOUT, program_status(&flash, 0u, data, sizeof data), "status");
        TEST_ASSERT_EQUAL_UINT32_MESSAGE((uint32_t)stalled_after, (uint32_t)words_written(), "no word after the stall");

        char msg[48];
        snprintf(msg, sizeof msg, "stalled after %d words: must end locked", stalled_after);
        TEST_ASSERT_BITS_HIGH_MESSAGE(FLASH_CR_LOCK_Msk, fake.CR, msg);
        TEST_ASSERT_BITS_LOW_MESSAGE(FLASH_CR_PG_Msk | FLASH_CR_PSIZE_Msk, fake.CR, msg);
    }
}

static void test_program_error_flag_stops_cleans_up_and_locks(void) {
    const uint32_t flags[] = {FLASH_SR_OPERR_Msk, FLASH_SR_WRPERR_Msk, FLASH_SR_PGAERR_Msk,
                              FLASH_SR_PGPERR_Msk, FLASH_SR_PGSERR_Msk};

    for (size_t i = 0u; i < sizeof flags / sizeof flags[0]; i++) {
        setUp();
        raise_when_written = 2;
        raise_flags = flags[i];

        TEST_ASSERT_EQUAL(FLASH_ERR_PROGRAM, program_status(&flash, 0u, data, sizeof data));
        TEST_ASSERT_EQUAL_UINT32(2u, (uint32_t)words_written());   // stopped right after the failing word
        assert_locked_and_idle();
        TEST_ASSERT_BITS_HIGH(ALL_ERRORS, fake.SR);                // flags cleared (ones written)
    }
}

static void test_program_error_on_the_last_word_is_still_reported(void) {
    raise_when_written = 4;
    raise_flags = FLASH_SR_PGPERR_Msk;

    TEST_ASSERT_EQUAL(FLASH_ERR_PROGRAM, program_status(&flash, 0u, data, sizeof data));
    assert_locked_and_idle();
}

static void test_program_end_of_operation_flag_is_not_an_error(void) {
    raise_when_written = 1;
    raise_flags = FLASH_SR_EOP_Msk;

    TEST_ASSERT_EQUAL(FLASH_OK, program_status(&flash, 0u, data, sizeof data));
    TEST_ASSERT_EQUAL_HEX32(word[3], mem[3]);
}

static void test_program_twice_in_a_row(void) {
    TEST_ASSERT_EQUAL(FLASH_OK, program_status(&flash, 0u, data, 8u));

    fake.CR &= ~(uint32_t)FLASH_CR_LOCK_Msk;                  // the next unlock
    TEST_ASSERT_EQUAL(FLASH_OK, program_status(&flash, 8u, &data[8], 8u));

    TEST_ASSERT_EQUAL_HEX32(word[2], mem[2]);
    TEST_ASSERT_EQUAL_HEX32(word[3], mem[3]);
    assert_locked_and_idle();
}

// ---- verifying --------------------------------------------------------------

static void load_data_into_memory(void) {
    for (size_t i = 0u; i < 4u; i++) {
        mem[i] = word[i];
    }
}

static void test_verify_matching_data(void) {
    load_data_into_memory();

    TEST_ASSERT_EQUAL(FLASH_OK, verify_status(&flash, 0u, data, sizeof data));
    TEST_ASSERT_EQUAL(FLASH_OK, verify_status(&flash, 8u, &data[8], 8u));
    TEST_ASSERT_EQUAL(FLASH_OK, verify_status(&flash, 4u, &data[4], 4u));
}

static void test_verify_touches_no_register(void) {
    load_data_into_memory();

    TEST_ASSERT_EQUAL(FLASH_OK, verify_status(&flash, 0u, data, sizeof data));
    TEST_ASSERT_EQUAL(FLASH_ERR_VERIFY, verify_status(&flash, 0u, &data[4], 8u));
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)waits);
    TEST_ASSERT_EQUAL_HEX32(KEYR_UNTOUCHED, fake.KEYR);
    TEST_ASSERT_EQUAL_HEX32(0u, fake.CR);
    TEST_ASSERT_EQUAL_HEX32(0u, fake.SR);
}

static void test_verify_detects_a_difference_in_every_word_and_byte(void) {
    for (size_t byte = 0u; byte < sizeof data; byte++) {
        load_data_into_memory();
        mem[byte / 4u] ^= (uint32_t)0x1u << ((byte % 4u) * 8u);     // flip one bit of that byte

        TEST_ASSERT_EQUAL_MESSAGE(FLASH_ERR_VERIFY, verify_status(&flash, 0u, data, sizeof data), "difference not found");
    }
}

static void test_verify_compares_only_the_requested_span(void) {
    load_data_into_memory();
    mem[3] ^= 0xFFu;                                                // differs, but outside the span

    TEST_ASSERT_EQUAL(FLASH_OK, verify_status(&flash, 0u, data, 12u));
    TEST_ASSERT_EQUAL(FLASH_ERR_VERIFY, verify_status(&flash, 0u, data, 16u));
}

static void test_verify_erased_memory_against_data(void) {
    TEST_ASSERT_EQUAL(FLASH_ERR_VERIFY, verify_status(&flash, 0u, data, 4u));
}

static void test_verify_reads_data_from_its_start_not_from_the_flash_offset(void) {
    mem[2] = word[0];                                               // data[0..3] belongs at offset 8

    TEST_ASSERT_EQUAL(FLASH_OK, verify_status(&flash, 8u, data, 4u));
}

static void test_verify_zero_length_is_ok(void) {
    TEST_ASSERT_EQUAL(FLASH_OK, verify_status(&flash, 0u, data, 0u));
    TEST_ASSERT_EQUAL(FLASH_OK, verify_status(&flash, (uint32_t)sizeof mem, data, 0u));
}

static void test_verify_argument_errors(void) {
    TEST_ASSERT_EQUAL(FLASH_ERR_NULL, verify_status(nullptr, 0u, data, 4u));
    TEST_ASSERT_EQUAL(FLASH_ERR_NULL, verify_status(&flash, 0u, nullptr, 4u));
    TEST_ASSERT_EQUAL(FLASH_ERR_ALIGN, verify_status(&flash, 2u, data, 4u));
    TEST_ASSERT_EQUAL(FLASH_ERR_ALIGN, verify_status(&flash, 0u, data, 3u));
    TEST_ASSERT_EQUAL(FLASH_ERR_RANGE, verify_status(&flash, 0u, data, sizeof mem + 4u));
    TEST_ASSERT_EQUAL(FLASH_ERR_RANGE, verify_status(&flash, 4u, data, sizeof mem));
    TEST_ASSERT_EQUAL(FLASH_ERR_RANGE, verify_status(&flash, 0xFFFFFFFCu, data, 8u));
    TEST_ASSERT_EQUAL(FLASH_ERR_RANGE, verify_status(&flash, 8u, data, SIZE_MAX - 3u));
}

// a program followed by a verify is the bootloader's actual use
static void test_program_then_verify(void) {
    TEST_ASSERT_EQUAL(FLASH_OK, program_status(&flash, 4u, &data[4], 12u));
    TEST_ASSERT_EQUAL(FLASH_OK, verify_status(&flash, 4u, &data[4], 12u));
    TEST_ASSERT_EQUAL(FLASH_ERR_VERIFY, verify_status(&flash, 4u, data, 12u));
}

// ---- regions ----------------------------------------------------------------

static void test_region_init_stores_offset_and_size(void) {
    Flash_Region_t r = {0};

    TEST_ASSERT_EQUAL(FLASH_OK, flash_region_init(&flash, 0x1000u, 0x400u, &r));
    TEST_ASSERT_EQUAL_UINT32(0x1000u, r.flash_offset);
    TEST_ASSERT_EQUAL_UINT32(0x400u, r.size);
}

static void test_region_init_accepts_the_whole_flash_and_its_last_word(void) {
    Flash_Region_t r = {0};

    TEST_ASSERT_EQUAL(FLASH_OK, flash_region_init(&flash, 0u, CHIP_SIZE, &r));
    TEST_ASSERT_EQUAL(FLASH_OK, flash_region_init(&flash, CHIP_SIZE - 4u, 4u, &r));
}

static void test_region_init_errors_leave_the_region_untouched(void) {
    Flash_t empty = {0};
    Flash_Region_t r = {.flash_offset = 777u, .size = 888u};

    TEST_ASSERT_EQUAL(FLASH_ERR_NULL, flash_region_init(nullptr, 0u, 4u, &r));
    TEST_ASSERT_EQUAL(FLASH_ERR_NULL, flash_region_init(&empty, 0u, 4u, &r));
    TEST_ASSERT_EQUAL(FLASH_ERR_NULL, flash_region_init(&flash, 0u, 4u, nullptr));

    TEST_ASSERT_EQUAL(FLASH_ERR_ALIGN, flash_region_init(&flash, 1u, 4u, &r));
    TEST_ASSERT_EQUAL(FLASH_ERR_ALIGN, flash_region_init(&flash, 2u, 4u, &r));
    TEST_ASSERT_EQUAL(FLASH_ERR_ALIGN, flash_region_init(&flash, 0u, 1u, &r));
    TEST_ASSERT_EQUAL(FLASH_ERR_ALIGN, flash_region_init(&flash, 0u, 6u, &r));

    TEST_ASSERT_EQUAL(FLASH_ERR_RANGE, flash_region_init(&flash, 0u, 0u, &r));                  // empty
    TEST_ASSERT_EQUAL(FLASH_ERR_RANGE, flash_region_init(&flash, 0u, CHIP_SIZE + 4u, &r));      // too big
    TEST_ASSERT_EQUAL(FLASH_ERR_RANGE, flash_region_init(&flash, CHIP_SIZE - 4u, 8u, &r));      // sticks out
    TEST_ASSERT_EQUAL(FLASH_ERR_RANGE, flash_region_init(&flash, CHIP_SIZE, 4u, &r));           // starts at the end
    TEST_ASSERT_EQUAL(FLASH_ERR_RANGE, flash_region_init(&flash, 0xFFFFFFFCu, 8u, &r));         // offset + size wraps
    TEST_ASSERT_EQUAL(FLASH_ERR_RANGE, flash_region_init(&flash, 8u, 0xFFFFFFFCu, &r));

    TEST_ASSERT_EQUAL_UINT32(777u, r.flash_offset);
    TEST_ASSERT_EQUAL_UINT32(888u, r.size);
}

static void test_region_erase_walks_the_sectors_of_the_region_in_order(void) {
    keys_unlock = true;
    const Flash_Region_t two = {.flash_offset = SECTOR_START[4], .size = SECTOR_START[6] - SECTOR_START[4]};

    const Flash_Result_t result = flash_region_erase(&flash, &two);

    TEST_ASSERT_EQUAL(FLASH_OK, result.status);
    TEST_ASSERT_EQUAL(FLASH_OP_ERASE, result.operation);
    TEST_ASSERT_EQUAL_UINT32(4u, (uint32_t)waits);                  // two waits per sector
    TEST_ASSERT_EQUAL_UINT32(4u, (snap[1].cr & FLASH_CR_SNB_Msk) >> FLASH_CR_SNB_Pos);
    TEST_ASSERT_EQUAL_UINT32(5u, (snap[3].cr & FLASH_CR_SNB_Msk) >> FLASH_CR_SNB_Pos);
}

static void test_region_erase_of_the_app_region_covers_sectors_4_to_7(void) {
    keys_unlock = true;
    Flash_Region_t app;
    TEST_ASSERT_EQUAL(FLASH_OK, flash_region_init(&flash, 64u * KIB, 448u * KIB, &app));

    const Flash_Result_t result = flash_region_erase(&flash, &app);

    TEST_ASSERT_EQUAL(FLASH_OK, result.status);
    TEST_ASSERT_EQUAL_UINT32(8u, (uint32_t)waits);
    for (uint32_t i = 0u; i < 4u; i++) {
        TEST_ASSERT_EQUAL_UINT32(4u + i, (snap[2u * i + 1u].cr & FLASH_CR_SNB_Msk) >> FLASH_CR_SNB_Pos);
    }
}

static void test_region_erase_of_the_whole_chip_covers_all_eight_sectors(void) {
    keys_unlock = true;
    Flash_Region_t all;
    TEST_ASSERT_EQUAL(FLASH_OK, flash_region_init(&flash, 0u, CHIP_SIZE, &all));

    const Flash_Result_t result = flash_region_erase(&flash, &all);

    TEST_ASSERT_EQUAL(FLASH_OK, result.status);
    TEST_ASSERT_EQUAL_UINT32(16u, (uint32_t)waits);
}

static void test_region_erase_refuses_a_region_that_is_not_whole_sectors(void) {
    const Flash_Region_t bad[] = {
        {.flash_offset = 4u, .size = 16u * KIB - 4u},                       // starts inside a sector
        {.flash_offset = 0u, .size = 16u * KIB - 4u},                       // ends inside a sector
        {.flash_offset = 0u, .size = 16u * KIB + 4u},                       // ends just past a boundary
        {.flash_offset = 8u * KIB, .size = 8u * KIB},                       // half a sector
        {.flash_offset = 64u * KIB, .size = 64u * KIB + 4u},                // sector 4 and a word more
        {.flash_offset = SECTOR_START[1], .size = 0u},                      // empty
    };

    for (size_t i = 0u; i < sizeof bad / sizeof bad[0]; i++) {
        setUp();

        const Flash_Result_t result = flash_region_erase(&flash, &bad[i]);

        TEST_ASSERT_EQUAL_MESSAGE(FLASH_ERR_ALIGN, result.status, "a partial sector was accepted");
        TEST_ASSERT_EQUAL(FLASH_OP_ERASE, result.operation);
        assert_nothing_touched();
    }
}

static void test_region_erase_null_arguments_touch_nothing(void) {
    Flash_t empty = {0};
    const Flash_Region_t one = {.flash_offset = 0u, .size = 16u * KIB};

    TEST_ASSERT_EQUAL(FLASH_ERR_NULL, flash_region_erase(nullptr, &one).status);
    TEST_ASSERT_EQUAL(FLASH_ERR_NULL, flash_region_erase(&empty, &one).status);
    TEST_ASSERT_EQUAL(FLASH_ERR_NULL, flash_region_erase(&flash, nullptr).status);
    assert_nothing_touched();
}

static void test_region_erase_stops_at_the_failing_sector_and_names_it(void) {
    keys_unlock = true;
    const Flash_Region_t three = {.flash_offset = SECTOR_START[4], .size = SECTOR_START[7] - SECTOR_START[4]};
    fail_at_wait = 2;                                               // sector 4 is done, sector 5 never starts

    const Flash_Result_t result = flash_region_erase(&flash, &three);

    TEST_ASSERT_EQUAL(FLASH_ERR_TIMEOUT, result.status);
    TEST_ASSERT_EQUAL(FLASH_OP_ERASE, result.operation);
    TEST_ASSERT_EQUAL_UINT32(5u, result.erase.sector);
    TEST_ASSERT_EQUAL_UINT32(3u, (uint32_t)waits);                  // sector 6 was not tried
}

static void test_region_erase_reports_the_hardware_error_flags(void) {
    const Flash_Region_t one = {.flash_offset = SECTOR_START[4], .size = SECTOR_START[5] - SECTOR_START[4]};
    raise_from_wait = 1;
    raise_flags = FLASH_SR_PGSERR_Msk;

    const Flash_Result_t result = flash_region_erase(&flash, &one);

    TEST_ASSERT_EQUAL(FLASH_ERR_PROGRAM, result.status);
    TEST_ASSERT_EQUAL_HEX32(FLASH_SR_PGSERR_Msk, result.code);
    TEST_ASSERT_EQUAL_UINT32(4u, result.erase.sector);
    TEST_ASSERT_NOT_EQUAL_UINT32(0u, result.line);
}

static void test_erase_success_result_is_clean(void) {
    const Flash_Region_t one = {.flash_offset = 0u, .size = 16u * KIB};

    const Flash_Result_t result = flash_region_erase(&flash, &one);

    TEST_ASSERT_EQUAL(FLASH_OK, result.status);
    TEST_ASSERT_EQUAL(FLASH_OP_ERASE, result.operation);
    TEST_ASSERT_EQUAL_UINT32(0u, result.code);
    TEST_ASSERT_EQUAL_UINT32(0u, result.line);
}

static void test_program_offset_is_relative_to_the_region(void) {
    Flash_Region_t inner;
    TEST_ASSERT_EQUAL(FLASH_OK, flash_region_init(&flash, 16u, 32u, &inner));      // words 4..11

    const Flash_Result_t result = flash_region_program(&flash, &inner, 0u, data, sizeof data);

    TEST_ASSERT_EQUAL(FLASH_OK, result.status);
    TEST_ASSERT_EQUAL_HEX32(ERASED, mem[3]);
    TEST_ASSERT_EQUAL_HEX32(word[0], mem[4]);
    TEST_ASSERT_EQUAL_HEX32(word[3], mem[7]);
    TEST_ASSERT_EQUAL_HEX32(ERASED, mem[8]);
}

static void test_program_cannot_leave_the_region_even_inside_the_flash(void) {
    Flash_Region_t inner;
    TEST_ASSERT_EQUAL(FLASH_OK, flash_region_init(&flash, 16u, 32u, &inner));

    // all of these lie inside mem and inside the flash, but not inside the region
    TEST_ASSERT_EQUAL(FLASH_ERR_RANGE, flash_region_program(&flash, &inner, 32u, data, 4u).status);
    TEST_ASSERT_EQUAL(FLASH_ERR_RANGE, flash_region_program(&flash, &inner, 20u, data, 16u).status);
    TEST_ASSERT_EQUAL(FLASH_ERR_RANGE, flash_region_program(&flash, &inner, 0u, data, 36u).status);
    TEST_ASSERT_EQUAL(FLASH_ERR_RANGE, flash_region_program(&flash, &inner, 0xFFFFFFFCu, data, 8u).status);
    assert_nothing_touched();
}

static void test_program_result_names_the_operation_and_where_it_was_decided(void) {
    const Flash_Result_t result = flash_region_program(&flash, &region, 1u, data, 4u);

    TEST_ASSERT_EQUAL(FLASH_ERR_ALIGN, result.status);
    TEST_ASSERT_EQUAL(FLASH_OP_PROGRAM, result.operation);
    TEST_ASSERT_NOT_EQUAL_UINT32(0u, result.line);
}

static void test_program_error_flags_are_reported_in_the_result_code(void) {
    raise_when_written = 2;
    raise_flags = FLASH_SR_PGPERR_Msk;

    const Flash_Result_t result = flash_region_program(&flash, &region, 0u, data, sizeof data);

    TEST_ASSERT_EQUAL(FLASH_ERR_PROGRAM, result.status);
    TEST_ASSERT_EQUAL_HEX32(FLASH_SR_PGPERR_Msk, result.code);
}

static void test_program_success_result_is_clean(void) {
    const Flash_Result_t result = flash_region_program(&flash, &region, 0u, data, sizeof data);

    TEST_ASSERT_EQUAL(FLASH_OK, result.status);
    TEST_ASSERT_EQUAL(FLASH_OP_PROGRAM, result.operation);
    TEST_ASSERT_EQUAL_UINT32(0u, result.code);
    TEST_ASSERT_EQUAL_UINT32(0u, result.line);
}

static void test_verify_offset_is_relative_to_the_region(void) {
    Flash_Region_t inner;
    TEST_ASSERT_EQUAL(FLASH_OK, flash_region_init(&flash, 16u, 32u, &inner));
    mem[4] = word[0];                                               // region offset 0 is word 4 of the memory

    TEST_ASSERT_EQUAL(FLASH_OK, flash_region_verify(&flash, &inner, 0u, data, 4u).status);
    TEST_ASSERT_EQUAL(FLASH_ERR_RANGE, flash_region_verify(&flash, &inner, 32u, data, 4u).status);
}

static void test_verify_reports_the_offset_of_the_first_difference(void) {
    load_data_into_memory();
    mem[2] ^= 0x1u;

    const Flash_Result_t result = flash_region_verify(&flash, &region, 4u, &data[4], 12u);

    TEST_ASSERT_EQUAL(FLASH_ERR_VERIFY, result.status);
    TEST_ASSERT_EQUAL(FLASH_OP_VERIFY, result.operation);
    TEST_ASSERT_EQUAL_UINT32(8u, result.code);                      // counted from the start of the region
}

int main(void) {
    UNITY_BEGIN();

    RUN_TEST(test_init_stores_the_handle);
    RUN_TEST(test_init_null_arguments);
    RUN_TEST(test_init_bad_sizes_and_out_untouched);
    RUN_TEST(test_unlock_writes_the_keys_and_reports_success);
    RUN_TEST(test_unlock_that_leaves_the_lock_set_is_reported);
    RUN_TEST(test_lock_sets_only_the_lock_bit);
    RUN_TEST(test_lock_unlock_null_handle);
    RUN_TEST(test_clear_errors_writes_ones_to_the_flags);
    RUN_TEST(test_has_errors_for_each_error_flag);
    RUN_TEST(test_has_errors_ignores_non_errors);
    RUN_TEST(test_has_errors_with_several_flags_and_null);
    RUN_TEST(test_erase_null_handle);
    RUN_TEST(test_erase_every_sector_sets_up_cr_before_starting);
    RUN_TEST(test_erase_waits_for_an_idle_chip_before_touching_cr);
    RUN_TEST(test_erase_replaces_stale_sector_bits);
    RUN_TEST(test_erase_clears_old_error_flags_before_starting);
    RUN_TEST(test_erase_does_not_touch_the_memory_array);
    RUN_TEST(test_erase_locked_flash_is_reported_and_not_started);
    RUN_TEST(test_erase_busy_chip_times_out_without_touching_anything);
    RUN_TEST(test_erase_timeout_after_start_cleans_up_and_locks);
    RUN_TEST(test_erase_error_flag_is_reported_for_each_flag);
    RUN_TEST(test_erase_end_of_operation_flag_is_not_an_error);
    RUN_TEST(test_erase_twice_leaves_no_state_behind);
    RUN_TEST(test_program_writes_little_endian_words);
    RUN_TEST(test_program_at_an_offset_leaves_neighbours_alone);
    RUN_TEST(test_program_is_a_plain_store_not_a_read_modify_write);
    RUN_TEST(test_program_last_word_of_the_flash);
    RUN_TEST(test_program_whole_flash);
    RUN_TEST(test_program_data_at_an_odd_address);
    RUN_TEST(test_program_cr_is_set_up_while_words_are_written);
    RUN_TEST(test_program_waits_between_words_and_after_the_last);
    RUN_TEST(test_program_zero_length_touches_nothing);
    RUN_TEST(test_program_argument_errors_touch_nothing);
    RUN_TEST(test_program_range_errors_touch_nothing);
    RUN_TEST(test_program_locked_flash_is_reported_and_nothing_is_written);
    RUN_TEST(test_program_stalled_chip_stops_cleans_up_and_locks);
    RUN_TEST(test_program_error_flag_stops_cleans_up_and_locks);
    RUN_TEST(test_program_error_on_the_last_word_is_still_reported);
    RUN_TEST(test_program_end_of_operation_flag_is_not_an_error);
    RUN_TEST(test_program_twice_in_a_row);
    RUN_TEST(test_verify_matching_data);
    RUN_TEST(test_verify_touches_no_register);
    RUN_TEST(test_verify_detects_a_difference_in_every_word_and_byte);
    RUN_TEST(test_verify_compares_only_the_requested_span);
    RUN_TEST(test_verify_erased_memory_against_data);
    RUN_TEST(test_verify_reads_data_from_its_start_not_from_the_flash_offset);
    RUN_TEST(test_verify_zero_length_is_ok);
    RUN_TEST(test_verify_argument_errors);
    RUN_TEST(test_program_then_verify);
    RUN_TEST(test_region_init_stores_offset_and_size);
    RUN_TEST(test_region_init_accepts_the_whole_flash_and_its_last_word);
    RUN_TEST(test_region_init_errors_leave_the_region_untouched);
    RUN_TEST(test_region_erase_walks_the_sectors_of_the_region_in_order);
    RUN_TEST(test_region_erase_of_the_app_region_covers_sectors_4_to_7);
    RUN_TEST(test_region_erase_of_the_whole_chip_covers_all_eight_sectors);
    RUN_TEST(test_region_erase_refuses_a_region_that_is_not_whole_sectors);
    RUN_TEST(test_region_erase_null_arguments_touch_nothing);
    RUN_TEST(test_region_erase_stops_at_the_failing_sector_and_names_it);
    RUN_TEST(test_region_erase_reports_the_hardware_error_flags);
    RUN_TEST(test_erase_success_result_is_clean);
    RUN_TEST(test_program_offset_is_relative_to_the_region);
    RUN_TEST(test_program_cannot_leave_the_region_even_inside_the_flash);
    RUN_TEST(test_program_result_names_the_operation_and_where_it_was_decided);
    RUN_TEST(test_program_error_flags_are_reported_in_the_result_code);
    RUN_TEST(test_program_success_result_is_clean);
    RUN_TEST(test_verify_offset_is_relative_to_the_region);
    RUN_TEST(test_verify_reports_the_offset_of_the_first_difference);

    return UNITY_END();
}
