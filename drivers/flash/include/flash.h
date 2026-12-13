//
// Created by ateco on 06/12/2026.
//

#ifndef BLINK_FLASH_H
#define BLINK_FLASH_H

#include <stdint.h>
#include <stddef.h>
#include "stm32f4xx.h"

typedef enum : uint8_t {
    FLASH_OK = 0,
    FLASH_ERR_NULL,
    FLASH_ERR_RANGE,
    FLASH_ERR_ALIGN,
    FLASH_ERR_TIMEOUT,
    FLASH_ERR_PROGRAM,
    FLASH_ERR_VERIFY,
    FLASH_ERR_LOCKED
} FLASH_STATUS;

typedef enum : uint8_t {
    FLASH_OP_ERASE = 0u,
    FLASH_OP_PROGRAM,
    FLASH_OP_VERIFY
} FLASH_OP;

// A bounded part of the flash. Every offset the driver takes is relative to the start of
// its region, and nothing outside the region can be erased, programmed or verified.
// Make one with flash_region_init(): the fields are only valid when it said FLASH_OK.
typedef struct {
    uint32_t flash_offset;   // where the region starts, from the start of the flash
    uint32_t size;           // in bytes
} Flash_Region_t;

// What a region operation did. `status` is the outcome. When it is not FLASH_OK:
//   operation  which operation failed
//   code       the detail: the SR error flags for a hardware error, the offset inside the
//              region of the first difference for a verify, 0 when there is nothing more
//   line       where in flash.c it was decided
//   erase.sector  the sector an erase stopped at
// `source` is left to the layer above, which knows what to call this driver in a log.
typedef struct {
    FLASH_STATUS status;
    FLASH_OP operation;
    uint32_t source;
    uint32_t code;
    uint32_t line;
    union {
        struct { uint32_t sector; } erase;
    };
} Flash_Result_t;

typedef struct {
    volatile uint32_t *memory;
    size_t size;
} Flash_Config;

typedef struct {
    FLASH_TypeDef *inner;
    volatile uint32_t *memory;
    size_t size;
} Flash_t;


[[nodiscard]]
FLASH_STATUS flash_init(
    FLASH_TypeDef *flash,
    Flash_Config config,
    Flash_t *out
);

// The region must lie inside the flash, start and end on a word, and not be empty.
[[nodiscard]]
FLASH_STATUS flash_region_init(
    const Flash_t *flash,
    uint32_t flash_offset,
    uint32_t size,
    Flash_Region_t *out
);

// Erases every sector of the region. The region has to start and end exactly on sector
// boundaries, otherwise nothing is erased and the status is FLASH_ERR_ALIGN.
[[nodiscard]]
Flash_Result_t flash_region_erase(const Flash_t *flash, const Flash_Region_t *region);

// `offset` is relative to the start of the region
[[nodiscard]]
Flash_Result_t flash_region_program(
    const Flash_t *flash,
    const Flash_Region_t *region,
    uint32_t offset,
    const uint8_t *data,
    size_t len
);

// `offset` is relative to the start of the region
[[nodiscard]]
Flash_Result_t flash_region_verify(
    const Flash_t *flash,
    const Flash_Region_t *region,
    uint32_t offset,
    const uint8_t *data,
    size_t len
);

[[nodiscard]]
FLASH_STATUS flash_unlock(const Flash_t *flash);

[[nodiscard]]
FLASH_STATUS flash_lock(const Flash_t *flash);

[[nodiscard]]
bool flash_has_errors(const Flash_t *flash);

[[nodiscard]]
FLASH_STATUS flash_clear_errors(const Flash_t *flash);


#define FLASH_ERROR_FLAGS (FLASH_SR_OPERR_Msk \
    | FLASH_SR_WRPERR_Msk \
    | FLASH_SR_PGAERR_Msk \
    | FLASH_SR_PGPERR_Msk \
    | FLASH_SR_PGSERR_Msk)

#endif //BLINK_FLASH_H
