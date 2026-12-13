#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>

#include "unity.h"
#include "stm32f4xx.h"
#include "bootloader.h"

// bootloader_erase_app / bootloader_write_app decide WHICH flash may be touched.
//
// They run here on top of the real flash driver, against a fake chip: a register block and
// a memory array the size of the whole flash. So these tests see what really reaches the
// chip, and above all that nothing at all reaches the bootloader's part of it (the first 64K)
// when a request leaves the app region, however the offset is built.
//
// The fake plays the hardware's part from inside __wrap_common_wait_for(), which the driver
// calls every time it waits for BSY.

#define ERASED 0xFFFFFFFFu
#define CHIP_SIZE (512u * 1024u)
#define MEM_WORDS (CHIP_SIZE / 4u)
#define APP_BASE_OFFSET 0x10000u      // the app starts 64K into the flash
#define MAX_ERASES 16u

#define KEY2 0xCDEF89ABu

static FLASH_TypeDef fake;
static volatile uint32_t mem[MEM_WORDS];
static Flash_t flash;

static uint8_t erased_sector[MAX_ERASES];   // every sector the chip was told to erase, in order
static size_t erase_count;

static bool refuses_keys;                   // the chip stays locked whatever the driver writes
static int fail_at_wait;                    // this wait (0-based) times out; -1 = never
static int raise_from_wait;                 // from this wait on, SR shows raise_flags
static uint32_t raise_flags;
static size_t waits;

bool __wrap_common_wait_for(const volatile uint32_t *reg, uint32_t mask, uint32_t value, uint32_t countdown) {
    (void)reg; (void)mask; (void)value; (void)countdown;

    const size_t index = waits++;

    if (!refuses_keys && fake.KEYR == KEY2) {
        fake.CR &= ~(uint32_t)FLASH_CR_LOCK_Msk;
    }

    // the chip starts the erase when STRT is set, and clears STRT itself
    if ((fake.CR & FLASH_CR_STRT_Msk) != 0u && (fake.CR & FLASH_CR_SER_Msk) != 0u) {
        TEST_ASSERT_TRUE(erase_count < MAX_ERASES);
        erased_sector[erase_count++] = (uint8_t)((fake.CR & FLASH_CR_SNB_Msk) >> FLASH_CR_SNB_Pos);
        fake.CR &= ~(uint32_t)FLASH_CR_STRT_Msk;
    }

    fake.SR = 0u;

    if (raise_from_wait >= 0 && index >= (size_t)raise_from_wait) {
        fake.SR = raise_flags;
    }

    if ((int)index == fail_at_wait) {
        fake.SR |= FLASH_SR_BSY_Msk;
        return false;
    }

    return true;
}

static size_t words_written(void) {
    size_t n = 0u;

    for (size_t i = 0u; i < MEM_WORDS; i++) {
        if (mem[i] != ERASED) {
            n++;
        }
    }

    return n;
}

static uint8_t buffer[64];
static uint8_t whole_region[APP_FLASH_SIZE];

void setUp(void) {
    memset(&fake, 0, sizeof fake);

    for (size_t i = 0u; i < MEM_WORDS; i++) {
        mem[i] = ERASED;
    }

    memset(erased_sector, 0xEE, sizeof erased_sector);
    erase_count = 0u;
    refuses_keys = false;
    fail_at_wait = -1;
    raise_from_wait = -1;
    raise_flags = 0u;
    waits = 0u;

    for (size_t i = 0u; i < sizeof buffer; i++) {
        buffer[i] = (uint8_t)(0x10u + i);
    }

    const Flash_Config config = {.memory = mem, .size = CHIP_SIZE};
    TEST_ASSERT_EQUAL(FLASH_OK, flash_init(&fake, config, &flash));
}

void tearDown(void) {}

// a word of buffer, the way the driver reads it
static uint32_t buffer_word(size_t index) {
    return (uint32_t)buffer[index * 4u]
         | (uint32_t)buffer[index * 4u + 1u] << 8
         | (uint32_t)buffer[index * 4u + 2u] << 16
         | (uint32_t)buffer[index * 4u + 3u] << 24;
}

// ============================ erase ============================

void test_erase_rejects_null_flash_and_touches_nothing(void) {
    Flash_Result_t result = bootloader_erase_app(nullptr);

    TEST_ASSERT_EQUAL(FLASH_ERR_NULL, result.status);
    TEST_ASSERT_EQUAL(FLASH_OP_ERASE, result.operation);
    TEST_ASSERT_EQUAL_UINT32(0u, erase_count);
}

void test_erase_erases_exactly_the_four_app_sectors_in_order(void) {
    Flash_Result_t result = bootloader_erase_app(&flash);

    TEST_ASSERT_EQUAL(FLASH_OK, result.status);
    TEST_ASSERT_EQUAL_UINT32(4u, erase_count);
    TEST_ASSERT_EQUAL_UINT8(4u, erased_sector[0]);
    TEST_ASSERT_EQUAL_UINT8(5u, erased_sector[1]);
    TEST_ASSERT_EQUAL_UINT8(6u, erased_sector[2]);
    TEST_ASSERT_EQUAL_UINT8(7u, erased_sector[3]);
}

void test_erase_never_touches_the_bootloader_sectors(void) {
    Flash_Result_t result = bootloader_erase_app(&flash);

    TEST_ASSERT_EQUAL(FLASH_OK, result.status);
    for (size_t i = 0; i < erase_count; i++) {
        TEST_ASSERT_TRUE_MESSAGE(erased_sector[i] >= 4u, "a bootloader sector (0..3) was erased");
        TEST_ASSERT_TRUE(erased_sector[i] <= 7u);
    }
}

void test_erase_stops_at_the_first_failure_and_names_the_sector(void) {
    // two waits per sector: the idle check, then the wait after the start
    for (size_t failing = 0; failing < 4u; failing++) {
        setUp();
        fail_at_wait = (int)(failing * 2u);

        Flash_Result_t result = bootloader_erase_app(&flash);

        TEST_ASSERT_EQUAL(FLASH_ERR_TIMEOUT, result.status);
        TEST_ASSERT_EQUAL_UINT32(4u + failing, result.erase.sector);
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(failing, erase_count, "kept erasing after a failure");
    }
}

void test_erase_reports_the_drivers_error_unchanged(void) {
    raise_from_wait = 3;                      // the wait after the start of the second sector
    raise_flags = FLASH_SR_PGSERR_Msk;

    Flash_Result_t result = bootloader_erase_app(&flash);

    TEST_ASSERT_EQUAL(FLASH_ERR_PROGRAM, result.status);
    TEST_ASSERT_EQUAL_HEX32(FLASH_SR_PGSERR_Msk, result.code);
    TEST_ASSERT_EQUAL_UINT32(5u, result.erase.sector);
}

void test_erase_with_a_locked_chip_is_reported(void) {
    refuses_keys = true;
    fake.CR = FLASH_CR_LOCK_Msk;

    Flash_Result_t result = bootloader_erase_app(&flash);

    TEST_ASSERT_EQUAL(FLASH_ERR_LOCKED, result.status);
    TEST_ASSERT_EQUAL_UINT32(0u, erase_count);
}

void test_erase_on_a_flash_that_is_too_small_for_the_app_touches_nothing(void) {
    const Flash_Config small = {.memory = mem, .size = 256u * 1024u};
    Flash_t small_flash;
    TEST_ASSERT_EQUAL(FLASH_OK, flash_init(&fake, small, &small_flash));

    Flash_Result_t result = bootloader_erase_app(&small_flash);

    TEST_ASSERT_EQUAL(FLASH_ERR_RANGE, result.status);
    TEST_ASSERT_EQUAL_UINT32(0u, erase_count);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)waits);
}

// ============================ write: arguments ============================

void test_write_rejects_null_flash(void) {
    Flash_Result_t result = bootloader_write_app(nullptr, 0u, buffer, 8u);

    TEST_ASSERT_EQUAL(FLASH_ERR_NULL, result.status);
    TEST_ASSERT_EQUAL(FLASH_OP_PROGRAM, result.operation);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)words_written());
}

void test_write_rejects_null_data(void) {
    Flash_Result_t result = bootloader_write_app(&flash, 0u, nullptr, 8u);

    TEST_ASSERT_EQUAL(FLASH_ERR_NULL, result.status);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)words_written());
}

void test_write_on_a_flash_that_is_too_small_for_the_app_touches_nothing(void) {
    const Flash_Config small = {.memory = mem, .size = 256u * 1024u};
    Flash_t small_flash;
    TEST_ASSERT_EQUAL(FLASH_OK, flash_init(&fake, small, &small_flash));

    Flash_Result_t result = bootloader_write_app(&small_flash, 0u, buffer, 8u);

    TEST_ASSERT_EQUAL(FLASH_ERR_RANGE, result.status);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)words_written());
}

// ============================ write: what reaches the chip ============================

void test_write_puts_the_data_at_the_app_offset_inside_the_flash(void) {
    Flash_Result_t result = bootloader_write_app(&flash, 0x400u, buffer, 32u);

    TEST_ASSERT_EQUAL(FLASH_OK, result.status);
    TEST_ASSERT_EQUAL_UINT32(8u, (uint32_t)words_written());

    for (size_t i = 0u; i < 8u; i++) {
        TEST_ASSERT_EQUAL_HEX32(buffer_word(i), mem[(APP_BASE_OFFSET + 0x400u) / 4u + i]);
    }
}

void test_write_translates_app_offsets_to_flash_offsets(void) {
    const uint32_t offsets[] = { 0u, 4u, 0x200u, 0x400u, 0x1FFFCu, 0x20000u };

    for (size_t i = 0; i < sizeof offsets / sizeof offsets[0]; i++) {
        setUp();

        Flash_Result_t result = bootloader_write_app(&flash, offsets[i], buffer, 4u);

        TEST_ASSERT_EQUAL(FLASH_OK, result.status);
        TEST_ASSERT_EQUAL_HEX32(buffer_word(0), mem[(APP_BASE_OFFSET + offsets[i]) / 4u]);
        TEST_ASSERT_EQUAL_UINT32(1u, (uint32_t)words_written());
    }
}

void test_write_at_app_offset_zero_never_goes_below_the_app(void) {
    Flash_Result_t result = bootloader_write_app(&flash, 0u, buffer, 4u);

    TEST_ASSERT_EQUAL(FLASH_OK, result.status);
    for (size_t i = 0u; i < APP_BASE_OFFSET / 4u; i++) {
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(ERASED, mem[i], "a word of the bootloader was written");
    }
    TEST_ASSERT_EQUAL_HEX32(buffer_word(0), mem[APP_BASE_OFFSET / 4u]);      // sector 4, not sector 3
}

void test_write_returns_the_drivers_error_unchanged(void) {
    raise_from_wait = 2;
    raise_flags = FLASH_SR_PGPERR_Msk;

    Flash_Result_t result = bootloader_write_app(&flash, 0u, buffer, 16u);

    TEST_ASSERT_EQUAL(FLASH_ERR_PROGRAM, result.status);
    TEST_ASSERT_EQUAL(FLASH_OP_PROGRAM, result.operation);
    TEST_ASSERT_EQUAL_HEX32(FLASH_SR_PGPERR_Msk, result.code);
}

void test_write_with_a_locked_chip_is_reported(void) {
    refuses_keys = true;
    fake.CR = FLASH_CR_LOCK_Msk;

    Flash_Result_t result = bootloader_write_app(&flash, 0u, buffer, 4u);

    TEST_ASSERT_EQUAL(FLASH_ERR_LOCKED, result.status);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)words_written());
}

void test_write_misaligned_is_refused(void) {
    TEST_ASSERT_EQUAL(FLASH_ERR_ALIGN, bootloader_write_app(&flash, 2u, buffer, 4u).status);
    TEST_ASSERT_EQUAL(FLASH_ERR_ALIGN, bootloader_write_app(&flash, 0u, buffer, 6u).status);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)words_written());
}

// ============================ write: the end of the app region ============================

void test_write_may_fill_the_last_bytes_of_the_region(void) {
    Flash_Result_t result = bootloader_write_app(&flash, APP_FLASH_SIZE - 8u, buffer, 8u);

    TEST_ASSERT_EQUAL(FLASH_OK, result.status);
    TEST_ASSERT_EQUAL_UINT32(2u, (uint32_t)words_written());
    TEST_ASSERT_EQUAL_HEX32(buffer_word(1), mem[MEM_WORDS - 1u]);            // the very last word of the chip
}

void test_write_may_fill_the_whole_region(void) {
    for (size_t i = 0u; i < sizeof whole_region; i++) {
        whole_region[i] = (uint8_t)(i | 1u);                                 // never 0xFF everywhere: it must show
    }

    Flash_Result_t result = bootloader_write_app(&flash, 0u, whole_region, APP_FLASH_SIZE);

    TEST_ASSERT_EQUAL(FLASH_OK, result.status);
    TEST_ASSERT_EQUAL_UINT32(APP_FLASH_SIZE / 4u, (uint32_t)words_written());
    for (size_t i = 0u; i < APP_BASE_OFFSET / 4u; i++) {
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(ERASED, mem[i], "a word of the bootloader was written");
    }
}

void test_write_one_word_past_the_end_is_refused(void) {
    Flash_Result_t result = bootloader_write_app(&flash, APP_FLASH_SIZE - 8u, buffer, 12u);

    TEST_ASSERT_EQUAL(FLASH_ERR_RANGE, result.status);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)words_written());
}

void test_write_one_byte_past_the_end_is_refused(void) {
    Flash_Result_t result = bootloader_write_app(&flash, APP_FLASH_SIZE - 4u, buffer, 5u);

    TEST_ASSERT_TRUE(result.status != FLASH_OK);     // refused as misaligned, before the range even matters
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)words_written());
}

void test_write_starting_at_the_end_is_refused(void) {
    TEST_ASSERT_EQUAL(FLASH_ERR_RANGE, bootloader_write_app(&flash, APP_FLASH_SIZE, buffer, 4u).status);
    TEST_ASSERT_EQUAL(FLASH_ERR_RANGE, bootloader_write_app(&flash, APP_FLASH_SIZE + 4u, buffer, 4u).status);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)words_written());
}

void test_write_longer_than_the_region_is_refused(void) {
    TEST_ASSERT_EQUAL(FLASH_ERR_RANGE, bootloader_write_app(&flash, 0u, buffer, APP_FLASH_SIZE + 4u).status);
    TEST_ASSERT_TRUE(bootloader_write_app(&flash, 0u, buffer, SIZE_MAX).status != FLASH_OK);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)words_written());
}

// offset + len wraps around 2^32 for these, a naive "offset + len > size" check passes them
void test_write_with_wrapping_offsets_is_refused(void) {
    TEST_ASSERT_EQUAL(FLASH_ERR_RANGE, bootloader_write_app(&flash, 0xFFFFFFFCu, buffer, 8u).status);
    TEST_ASSERT_TRUE(bootloader_write_app(&flash, 0xFFFFFFFFu, buffer, 1u).status != FLASH_OK);
    TEST_ASSERT_EQUAL(FLASH_ERR_RANGE, bootloader_write_app(&flash, 0xFFFF0000u, buffer, 0x10004u).status);
    TEST_ASSERT_TRUE(bootloader_write_app(&flash, 0xFFFFFFFFu, buffer, SIZE_MAX).status != FLASH_OK);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)words_written());
}

// offsets that would land in the bootloader (0x0 .. 0xFFFF in flash) if a negative or
// wrapped value were translated: they must be refused, never written
void test_write_never_reaches_the_bootloader_sectors(void) {
    const uint32_t offsets[] = { 0xFFFF0000u, 0xFFFFC000u, 0xFFFFFFF0u, 0x80000000u, 0x7FFFFFFFu, 0x00080000u };

    for (size_t i = 0; i < sizeof offsets / sizeof offsets[0]; i++) {
        setUp();

        Flash_Result_t result = bootloader_write_app(&flash, offsets[i], buffer, 4u);

        TEST_ASSERT_TRUE(result.status != FLASH_OK);
        TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)words_written());
    }
}

void test_a_refused_write_does_not_change_what_an_earlier_write_left(void) {
    TEST_ASSERT_EQUAL(FLASH_OK, bootloader_write_app(&flash, 0x100u, buffer, 4u).status);
    TEST_ASSERT_EQUAL(FLASH_ERR_RANGE, bootloader_write_app(&flash, APP_FLASH_SIZE, buffer, 4u).status);

    TEST_ASSERT_EQUAL_UINT32(1u, (uint32_t)words_written());
    TEST_ASSERT_EQUAL_HEX32(buffer_word(0), mem[(APP_BASE_OFFSET + 0x100u) / 4u]);
}

int main(void) {
    UNITY_BEGIN();

    RUN_TEST(test_erase_rejects_null_flash_and_touches_nothing);
    RUN_TEST(test_erase_erases_exactly_the_four_app_sectors_in_order);
    RUN_TEST(test_erase_never_touches_the_bootloader_sectors);
    RUN_TEST(test_erase_stops_at_the_first_failure_and_names_the_sector);
    RUN_TEST(test_erase_reports_the_drivers_error_unchanged);
    RUN_TEST(test_erase_with_a_locked_chip_is_reported);
    RUN_TEST(test_erase_on_a_flash_that_is_too_small_for_the_app_touches_nothing);

    RUN_TEST(test_write_rejects_null_flash);
    RUN_TEST(test_write_rejects_null_data);
    RUN_TEST(test_write_on_a_flash_that_is_too_small_for_the_app_touches_nothing);
    RUN_TEST(test_write_puts_the_data_at_the_app_offset_inside_the_flash);
    RUN_TEST(test_write_translates_app_offsets_to_flash_offsets);
    RUN_TEST(test_write_at_app_offset_zero_never_goes_below_the_app);
    RUN_TEST(test_write_returns_the_drivers_error_unchanged);
    RUN_TEST(test_write_with_a_locked_chip_is_reported);
    RUN_TEST(test_write_misaligned_is_refused);

    RUN_TEST(test_write_may_fill_the_last_bytes_of_the_region);
    RUN_TEST(test_write_may_fill_the_whole_region);
    RUN_TEST(test_write_one_word_past_the_end_is_refused);
    RUN_TEST(test_write_one_byte_past_the_end_is_refused);
    RUN_TEST(test_write_starting_at_the_end_is_refused);
    RUN_TEST(test_write_longer_than_the_region_is_refused);
    RUN_TEST(test_write_with_wrapping_offsets_is_refused);
    RUN_TEST(test_write_never_reaches_the_bootloader_sectors);
    RUN_TEST(test_a_refused_write_does_not_change_what_an_earlier_write_left);

    return UNITY_END();
}
