//
// Created by ateco on 05/12/2026.
//

#ifndef BLINK_BOOTLOADER_H
#define BLINK_BOOTLOADER_H

#include "image.h"

#include "flash.h"


typedef struct {
    const Flash_t *flash;
    uint32_t app_offset;
    const uint8_t *data;
    size_t len;
} BootLoader_Writer_App_Request_t;

[[noreturn]]
void bootloader_jump(Image_Entry entry);

// Erases the whole app region, and only that
[[nodiscard]]
Flash_Result_t bootloader_erase_app(const Flash_t *flash);

// `app_offset` counts from the start of the app region
[[nodiscard]]
Flash_Result_t bootloader_write_app(
    const Flash_t *flash,
    uint32_t app_offset,
    const uint8_t *data,
    size_t len
);

#endif //BLINK_BOOTLOADER_H
