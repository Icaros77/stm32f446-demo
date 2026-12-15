//
// Created by ateco on 24/11/2026.
//

#include "common.h"

[[nodiscard]]
bool common_wait_for(
    const volatile uint32_t *reg,
    const uint32_t mask,
    const uint32_t value,
    uint32_t countdown
) {


    while ((*reg & mask) != value) {
        countdown--;

        if (countdown == 0) {
            return false;
        }
    }

    return true;
}

[[nodiscard]]
size_t common_format_i32(int32_t value, char *buf, size_t cap) {

    if (buf == nullptr) {
        return 0u;
    }

    if (cap == 0) {
        return 0u;
    }

    char tmp[10];
    size_t n = 0;

    bool negative = value < 0;

    uint32_t magnitude = negative ? 0u - (uint32_t)value : (uint32_t)value;

    do {
        tmp[n++] = (char)('0' + magnitude % 10u);
        magnitude /= 10u;
    } while (magnitude != 0);

    if (negative && n + 1 > cap) {
        return 0u;
    }

    if (!negative && n > cap) {
        return 0u;
    }

    size_t pos = 0;

    if (negative) {
        buf[pos++] = '-';
    }

    for (size_t i = n; i > 0; i--) {
        buf[pos++] = tmp[i - 1];
    }

    return pos;
}

bool common_format_field(
    char *buf, const size_t cap, size_t *pos, const char *name, const int32_t value, const char separator
) {

    if (buf == nullptr || pos == nullptr || name == nullptr) {
        return false;
    }

    for (; *name != '\0'; name++) {
        if (*pos >= cap) {
            return false;
        }

        buf[(*pos)++] = *name;
    }

    const size_t written = common_format_i32(value, &buf[*pos], cap - *pos);

    if (written == 0u || *pos + written >= cap) {            // the separator has to fit as well
        return false;
    }

    *pos += written;
    buf[(*pos)++] = separator;

    return true;
}

[[nodiscard]]
uint32_t common_crc32(const uint8_t *data, const size_t len) {
    return common_crc32_update(0, data, len);
}

[[nodiscard]]
uint32_t common_crc32_update(uint32_t crc, const uint8_t *data, const size_t len) {

    if (len == 0u || data == nullptr) {
        return crc;
    }

    crc = ~crc;

    for (size_t i = 0; i < len; i++) {
        crc = crc ^ data[i];

        for (size_t bit = 0; bit < 8; bit++) {
            if (crc & 1u) {
                crc = (crc >> 1) ^ 0xEDB8'8320u;
            } else {
                crc = crc >> 1;
            }
        }
    }

    return ~crc;
}


[[nodiscard]]
uint32_t common_read_le_u32(const uint8_t *byte, const size_t offset) {
    return (uint32_t) byte[offset]
        | ((uint32_t) byte[offset + 1] << 8)
        | ((uint32_t) byte[offset + 2] << 16)
        | ((uint32_t) byte[offset + 3] << 24);
}