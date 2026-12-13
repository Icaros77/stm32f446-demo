//
// Created by ateco on 05/12/2026.
//

#ifndef BLINK_IMAGE_HEADER_H
#define BLINK_IMAGE_HEADER_H

#include <stdint.h>
#include <stddef.h>

typedef enum : uint8_t {
    IMAGE_OK = 0u,
    IMAGE_ERR_NULL,
    IMAGE_ERR_MAGIC,
    IMAGE_ERR_VERSION,
    IMAGE_ERR_SIZE,
    IMAGE_ERR_STACK,
    IMAGE_ERR_ENTRY,
    IMAGE_ERR_CRC
} IMAGE_STATUS;

typedef struct {
    uint32_t magic;
    uint32_t header_ver;
    uint32_t size;
    uint32_t crc32;
    uint32_t app_version;
    uint32_t reserved[3];
} Image_Header;

typedef struct {
    uint32_t value;
} Stack_Pointer;

typedef struct {
    uint32_t value;
} Reset_Vector;

typedef struct {
    Stack_Pointer sp;
    Reset_Vector rv;
} Image_Entry;

// TODO create designed Log structs and Result structs


[[nodiscard]]
IMAGE_STATUS image_get_entry(const uint8_t *base, size_t max_size, Image_Entry *out);

[[nodiscard]]
IMAGE_STATUS image_validate(const uint8_t *base, size_t max_size);

#define APP_FLASH_BASE 0x08010000u
#define APP_FLASH_SIZE (448u * 1024u)
#define RAM_START 0x20000000u
#define RAM_END 0x20020000u

// The app lives in flash sectors 4..7 (64K + 3 x 128K = 448K = APP_FLASH_SIZE).
// Sectors 0..3 belong to the bootloader and must never be erased or written by it.
#define APP_FIRST_SECTOR 4u
#define APP_SECTOR_COUNT 4u

#define IMAGE_MAGIC 0xB007AB1Eu
#define IMAGE_HEADER_VERSION 1u
#define IMAGE_HEADER_OFFSET 0x200u
#define IMAGE_HEADER_END (IMAGE_HEADER_OFFSET + sizeof(Image_Header))

#define IMAGE_MAGIC_OFFSET (IMAGE_HEADER_OFFSET + offsetof(Image_Header, magic))
#define IMAGE_HEADER_VERSION_OFFSET (IMAGE_HEADER_OFFSET + offsetof(Image_Header, header_ver))
#define IMAGE_SIZE_OFFSET (IMAGE_HEADER_OFFSET + offsetof(Image_Header, size))
#define IMAGE_CRC_OFFSET (IMAGE_HEADER_OFFSET + offsetof(Image_Header, crc32))
#define IMAGE_APP_VERSION_OFFSET (IMAGE_HEADER_OFFSET + offsetof(Image_Header, app_version))
#define IMAGE_RESERVED_OFFSET (IMAGE_HEADER_OFFSET + offsetof(Image_Header, reserved))

_Static_assert(sizeof(Image_Header) == 32, "header layout is a contract");
_Static_assert(offsetof(Image_Header, crc32) == 12, "offset must be 12");
_Static_assert(IMAGE_MAGIC == 0xB007AB1Eu, "IMAGE_MAGIC must be 0xB007AB1Eu");
_Static_assert(IMAGE_HEADER_VERSION == 1, "IMAGE_HEADER_VERSION must be 1");

#endif //BLINK_IMAGE_HEADER_H
