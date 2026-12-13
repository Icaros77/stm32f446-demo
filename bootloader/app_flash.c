//
// Flash policy of the bootloader: which part of the flash it may touch.
//
// The flash driver only knows the chip (any sector, any address in range). This file is
// the one place that knows the app region, so a host talking over the wire can never
// erase or program the bootloader's own sectors.
//

#include "bootloader.h"

// sector 4 is 64K, sectors 5..7 are 128K each
_Static_assert(
    APP_SECTOR_COUNT == 4u && (64u * 1024u + 3u * 128u * 1024u) == APP_FLASH_SIZE,
    "app sectors must cover exactly the app region"
);

// the driver addresses flash from its start, the app region starts here
#define APP_OFFSET_IN_FLASH (APP_FLASH_BASE - FLASH_BASE)

// The one place that says which part of the flash the host can reach. Everything here works
// on this region and nothing else, so no offset from the wire can get to the bootloader.
[[nodiscard]]
static FLASH_STATUS app_region(const Flash_t *flash, Flash_Region_t *out) {
    return flash_region_init(flash, APP_OFFSET_IN_FLASH, APP_FLASH_SIZE, out);
}

[[nodiscard]]
Flash_Result_t bootloader_erase_app(const Flash_t *flash) {

    Flash_Region_t region;
    auto const status = app_region(flash, &region);

    if (status != FLASH_OK) {
        return (Flash_Result_t) { .status = status, .operation = FLASH_OP_ERASE, .line = __LINE__ };
    }

    return flash_region_erase(flash, &region);
}

// `app_offset` counts from the start of the app region, as the host sends it
[[nodiscard]]
Flash_Result_t bootloader_write_app(
    const Flash_t *flash,
    const uint32_t app_offset,
    const uint8_t *data,
    const size_t len
) {

    Flash_Region_t region;
    auto const status = app_region(flash, &region);

    if (status != FLASH_OK) {
        return (Flash_Result_t) { .status = status, .operation = FLASH_OP_PROGRAM, .line = __LINE__ };
    }

    return flash_region_program(flash, &region, app_offset, data, len);
}
