//
// Created by ateco on 06/12/2026.
//

#include "flash.h"

#include <stdbool.h>

#include "common.h"

#define FLASH_CR_PSIZE_32_BITS_Msk (0b10u << FLASH_CR_PSIZE_Pos)

static constexpr uint32_t KEY1 = 0x45670123;
static constexpr uint32_t KEY2 = 0xCDEF89AB;

// The sectors of the STM32F446: 4 x 16K, 1 x 64K, 3 x 128K. Entry n is where sector n
// starts, and the last entry is the end of the flash.
#define KIB 1024u
#define SECTOR_COUNT 8u
static const uint32_t sector_start[SECTOR_COUNT + 1u] = {
    0u, 16u * KIB, 32u * KIB, 48u * KIB, 64u * KIB, 128u * KIB, 256u * KIB, 384u * KIB, 512u * KIB
};

// What an operation reports. __LINE__ is the line of the place that decided, so these are
// macros and not functions.
#define RESULT_OK(op) ((Flash_Result_t){ .operation = (op) })
#define RESULT_FAILED(op, failed_status, detail) \
    ((Flash_Result_t){ .status = (failed_status), .operation = (op), .code = (detail), .line = __LINE__ })

[[nodiscard]]
static bool is_flash_init(const Flash_t *flash) {

    if (flash == nullptr || flash->inner == nullptr || flash->memory == nullptr) {
        return false;
    }

    return true;
}

static bool is_busy(const Flash_t *flash) {
    if (!is_flash_init(flash)) {
        return false;
    }

    return !common_wait_for(&flash->inner->SR, FLASH_SR_BSY_Msk, 0u, 100'000'000);
}


[[nodiscard]]
bool flash_has_errors(const Flash_t *flash) {

    if (!is_flash_init(flash)) {
        return false;
    }

    return (flash->inner->SR & FLASH_ERROR_FLAGS) != 0u;
}


[[nodiscard]]
FLASH_STATUS flash_init(
    FLASH_TypeDef *flash,
    const Flash_Config config,
    Flash_t *out
) {

    if (flash == nullptr || config.memory == nullptr || out == nullptr) {
        return FLASH_ERR_NULL;
    }

    if (config.size == 0 || config.size % 4 != 0) {
        return FLASH_ERR_RANGE;
    }

    out->inner = flash;
    out->memory = config.memory;
    out->size = config.size;

    return FLASH_OK;
}

[[nodiscard]]
static Flash_Result_t erase_sector(const Flash_t *flash, const uint8_t sector) {

    if (!is_flash_init(flash)) {
        return RESULT_FAILED(FLASH_OP_ERASE, FLASH_ERR_NULL, 0u);
    }

    if (sector >= SECTOR_COUNT) {
        return RESULT_FAILED(FLASH_OP_ERASE, FLASH_ERR_RANGE, 0u);
    }

    if (is_busy(flash)) {
        return RESULT_FAILED(FLASH_OP_ERASE, FLASH_ERR_TIMEOUT, 0u);
    }

    auto const status = flash_unlock(flash);

    if (status != FLASH_OK) {
        return RESULT_FAILED(FLASH_OP_ERASE, status, 0u);
    }

    (void)flash_clear_errors(flash);

    flash->inner->CR &= ~(uint32_t)(FLASH_CR_SNB_Msk | FLASH_CR_PSIZE_Msk);
    flash->inner->CR |= FLASH_CR_SER_Msk;
    flash->inner->CR |= ((uint32_t)sector) << FLASH_CR_SNB_Pos;
    flash->inner->CR |= FLASH_CR_PSIZE_32_BITS_Msk;

    flash->inner->CR |= FLASH_CR_STRT_Msk;

    if (is_busy(flash)) {
        flash->inner->CR &= ~(uint32_t)(FLASH_CR_SER_Msk | FLASH_CR_SNB_Msk | FLASH_CR_PSIZE_32_BITS_Msk);
        (void)flash_lock(flash);

        return RESULT_FAILED(FLASH_OP_ERASE, FLASH_ERR_TIMEOUT, 0u);
    }

    flash->inner->CR &= ~(uint32_t)(FLASH_CR_SER_Msk | FLASH_CR_SNB_Msk | FLASH_CR_PSIZE_32_BITS_Msk);
    (void)flash_lock(flash);

    if (flash_has_errors(flash)) {
        auto const flags = flash->inner->SR & FLASH_ERROR_FLAGS;

        (void)flash_clear_errors(flash);
        return RESULT_FAILED(FLASH_OP_ERASE, FLASH_ERR_PROGRAM, flags);
    }

    return RESULT_OK(FLASH_OP_ERASE);
}

[[nodiscard]]
FLASH_STATUS flash_region_init(
    const Flash_t *flash,
    const uint32_t flash_offset,
    const uint32_t size,
    Flash_Region_t *out
) {

    if (!is_flash_init(flash) || out == nullptr) {
        return FLASH_ERR_NULL;
    }

    if (flash_offset % 4u != 0u || size % 4u != 0u) {
        return FLASH_ERR_ALIGN;
    }

    // written as a subtraction on purpose: "flash_offset + size" wraps around for huge values
    if (size == 0u || flash_offset > flash->size || size > flash->size - flash_offset) {
        return FLASH_ERR_RANGE;
    }

    out->flash_offset = flash_offset;
    out->size = size;

    return FLASH_OK;
}

[[nodiscard]]
Flash_Result_t flash_region_erase(const Flash_t *flash, const Flash_Region_t *region) {

    if (!is_flash_init(flash) || region == nullptr) {
        return RESULT_FAILED(FLASH_OP_ERASE, FLASH_ERR_NULL, 0u);
    }

    auto const end = region->flash_offset + region->size;

    uint32_t first = SECTOR_COUNT;
    uint32_t last = SECTOR_COUNT;

    for (uint32_t s = 0u; s < SECTOR_COUNT; s++) {
        if (sector_start[s] == region->flash_offset) {
            first = s;
        }
        if (sector_start[s + 1u] == end) {
            last = s;
        }
    }

    // a sector can only be erased whole: the region has to match the sectors exactly
    if (first == SECTOR_COUNT || last == SECTOR_COUNT || last < first) {
        return RESULT_FAILED(FLASH_OP_ERASE, FLASH_ERR_ALIGN, 0u);
    }

    for (uint32_t s = first; s <= last; s++) {
        auto result = erase_sector(flash, (uint8_t)s);

        if (result.status != FLASH_OK) {
            result.erase.sector = s;
            return result;
        }
    }

    return RESULT_OK(FLASH_OP_ERASE);
}

[[nodiscard]]
Flash_Result_t flash_region_program(
    const Flash_t *flash,
    const Flash_Region_t *region,
    const uint32_t offset,
    const uint8_t *data,
    const size_t len
) {

    if (!is_flash_init(flash) || region == nullptr || data == nullptr) {
        return RESULT_FAILED(FLASH_OP_PROGRAM, FLASH_ERR_NULL, 0u);
    }

    if (offset % 4u != 0u || len % 4u != 0u) {
        return RESULT_FAILED(FLASH_OP_PROGRAM, FLASH_ERR_ALIGN, 0u);
    }

    if (offset > region->size || len > region->size - offset) {
        return RESULT_FAILED(FLASH_OP_PROGRAM, FLASH_ERR_RANGE, 0u);
    }

    if (len == 0u) {
        return RESULT_OK(FLASH_OP_PROGRAM);
    }

    auto const status = flash_unlock(flash);

    if (status != FLASH_OK) {
        return RESULT_FAILED(FLASH_OP_PROGRAM, status, 0u);
    }

    flash->inner->CR |= FLASH_CR_PG_Msk | FLASH_CR_PSIZE_32_BITS_Msk;

    Flash_Result_t result = RESULT_OK(FLASH_OP_PROGRAM);

    auto const first_word = (region->flash_offset + offset) / 4u;

    for (size_t i = 0; i < len / 4; i++) {

        if (is_busy(flash)) {
            result = RESULT_FAILED(FLASH_OP_PROGRAM, FLASH_ERR_TIMEOUT, 0u);
            break;
        }

        flash->memory[first_word + i] = common_read_le_u32(data, i * 4u);

        if (is_busy(flash)) {
            result = RESULT_FAILED(FLASH_OP_PROGRAM, FLASH_ERR_TIMEOUT, 0u);
            break;
        }

        if (flash_has_errors(flash)) {
            result = RESULT_FAILED(FLASH_OP_PROGRAM, FLASH_ERR_PROGRAM, flash->inner->SR & FLASH_ERROR_FLAGS);
            break;
        }
    }

    flash->inner->CR &= ~(uint32_t)(FLASH_CR_PG_Msk | FLASH_CR_PSIZE_32_BITS_Msk);
    (void)flash_clear_errors(flash);
    (void)flash_lock(flash);

    return result;
}

[[nodiscard]]
Flash_Result_t flash_region_verify(
    const Flash_t *flash,
    const Flash_Region_t *region,
    const uint32_t offset,
    const uint8_t *data,
    const size_t len
) {
    if (!is_flash_init(flash) || region == nullptr || data == nullptr) {
        return RESULT_FAILED(FLASH_OP_VERIFY, FLASH_ERR_NULL, 0u);
    }

    if (offset % 4u != 0u || len % 4u != 0u) {
        return RESULT_FAILED(FLASH_OP_VERIFY, FLASH_ERR_ALIGN, 0u);
    }

    if (offset > region->size || len > region->size - offset) {
        return RESULT_FAILED(FLASH_OP_VERIFY, FLASH_ERR_RANGE, 0u);
    }

    auto const first_word = (region->flash_offset + offset) / 4u;

    for (size_t i = 0; i < len / 4; i++) {

        if (flash->memory[first_word + i] != common_read_le_u32(data, i * 4u)) {
            return RESULT_FAILED(FLASH_OP_VERIFY, FLASH_ERR_VERIFY, offset + (uint32_t)(i * 4u));
        }
    }

    return RESULT_OK(FLASH_OP_VERIFY);
}

[[nodiscard]]
FLASH_STATUS flash_unlock(const Flash_t *flash) {

    if (!is_flash_init(flash)) {
        return FLASH_ERR_NULL;
    }

    flash->inner->KEYR = KEY1;
    flash->inner->KEYR = KEY2;

    if ((flash->inner->CR & FLASH_CR_LOCK_Msk) != 0u) {
        return FLASH_ERR_LOCKED;
    }

    return FLASH_OK;
}

[[nodiscard]]
FLASH_STATUS flash_lock(const Flash_t *flash) {

    if (!is_flash_init(flash)) {
        return FLASH_ERR_NULL;
    }

    flash->inner->CR |= FLASH_CR_LOCK_Msk;

    return FLASH_OK;
}


[[nodiscard]]
FLASH_STATUS flash_clear_errors(const Flash_t *flash) {

    if (!is_flash_init(flash)) {
        return FLASH_ERR_NULL;
    }

    flash->inner->SR = FLASH_SR_EOP_Msk
            | FLASH_SR_OPERR_Msk
            | FLASH_SR_WRPERR_Msk
            | FLASH_SR_PGAERR_Msk
            | FLASH_SR_PGPERR_Msk
            | FLASH_SR_PGSERR_Msk
            | FLASH_SR_RDERR_Msk;

    return FLASH_OK;
}
