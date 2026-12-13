//
// Created by ateco on 05/12/2026.
//

#include "image.h"
#include "common.h"


[[nodiscard]]
static Stack_Pointer image_read_stack_pointer(const uint8_t *base) {

    const uint32_t value = common_read_le_u32(base, 0u);
    return (Stack_Pointer) {.value = value};
}

[[nodiscard]]
static Reset_Vector image_read_reset_vector(const uint8_t *base) {

    const uint32_t value = common_read_le_u32(base, 4u);

    return (Reset_Vector) {.value = value};
}

[[nodiscard]]
static Image_Header image_read_header(const uint8_t *base) {

    const uint32_t magic = common_read_le_u32(base, IMAGE_MAGIC_OFFSET);
    const uint32_t header_ver = common_read_le_u32(base, IMAGE_HEADER_VERSION_OFFSET);
    const uint32_t image_size = common_read_le_u32(base, IMAGE_SIZE_OFFSET);
    const uint32_t crc = common_read_le_u32(base, IMAGE_CRC_OFFSET);
    const uint32_t app_version = common_read_le_u32(base, IMAGE_APP_VERSION_OFFSET);

    auto image_header = (Image_Header) {
        .magic = magic,
        .header_ver = header_ver,
        .size = image_size,
        .crc32 = crc,
        .app_version = app_version,
        .reserved = {
            common_read_le_u32(base, IMAGE_RESERVED_OFFSET + 0u * 4u),
            common_read_le_u32(base, IMAGE_RESERVED_OFFSET + 1u * 4u),
            common_read_le_u32(base, IMAGE_RESERVED_OFFSET + 2u * 4u),
        }
    };

    return image_header;
}

[[nodiscard]]
IMAGE_STATUS image_validate(const uint8_t *base, const size_t max_size) {

    if (base == nullptr) {
        return IMAGE_ERR_NULL;
    }

    if (max_size < IMAGE_HEADER_END) {
        return IMAGE_ERR_SIZE;
    }

    auto const sp = image_read_stack_pointer(base);
    auto const rv = image_read_reset_vector(base);
    auto const image_header = image_read_header(base);

    if (image_header.magic != IMAGE_MAGIC) {
        return IMAGE_ERR_MAGIC;
    }

    if (image_header.header_ver != IMAGE_HEADER_VERSION) {
        return IMAGE_ERR_VERSION;
    }

    if (image_header.size < IMAGE_HEADER_END || image_header.size > max_size) {
        return IMAGE_ERR_SIZE;
    }

    if (image_header.size % 4 != 0) {
        return IMAGE_ERR_SIZE;
    }

    if (sp.value <= RAM_START || sp.value > RAM_END) {
        return IMAGE_ERR_STACK;
    }

    if (sp.value % 8 != 0) {
        return IMAGE_ERR_STACK;
    }

    if ((rv.value & 1u) == 0u) {
        return IMAGE_ERR_ENTRY;
    }

    const uint32_t entry = rv.value & ~1u;

    if (entry < APP_FLASH_BASE + IMAGE_HEADER_END) {
        return IMAGE_ERR_ENTRY;
    }

    if (entry >= APP_FLASH_BASE + image_header.size) {
        return IMAGE_ERR_ENTRY;
    }

    constexpr uint8_t hole[4] = {0, 0, 0, 0};

    uint32_t crc = common_crc32(base, IMAGE_CRC_OFFSET);
    crc = common_crc32_update(crc, hole, sizeof hole);
    crc = common_crc32_update(crc, base + IMAGE_CRC_OFFSET + 4u, image_header.size - (IMAGE_CRC_OFFSET + 4u));

    if (image_header.crc32 != crc) {
        return IMAGE_ERR_CRC;
    }

    return IMAGE_OK;
}

[[nodiscard]]
IMAGE_STATUS image_get_entry(const uint8_t *base, const size_t max_size, Image_Entry *out) {

    if (base == nullptr || out == nullptr) {
        return IMAGE_ERR_NULL;
    }

    auto const status = image_validate(base, max_size);

    if (status != IMAGE_OK) {
        return status;
    }

    out->sp = image_read_stack_pointer(base);
    out->rv = image_read_reset_vector(base);

    return IMAGE_OK;
}