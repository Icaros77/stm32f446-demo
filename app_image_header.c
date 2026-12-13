//
// Created by ateco on 06/12/2026.
//


#include "image.h"

extern const uint32_t _image_end; // found in f446.ld

__attribute__((section(".image_header"), used))
const Image_Header image_header = {
    .magic = IMAGE_MAGIC,
    .header_ver = IMAGE_HEADER_VERSION,
    .size = (uint32_t)&_image_end - APP_FLASH_BASE,
    .crc32 = 0xFF'FF'FF'FFu,
    .app_version = 1u,
    .reserved = {0xFF'FF'FF'FFu, 0xFF'FF'FF'FFu, 0xFF'FF'FF'FFu},
};