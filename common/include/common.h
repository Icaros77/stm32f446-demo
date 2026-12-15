//
// Created by ateco on 24/11/2026.
//

#ifndef BLINK_COMMON_H
#define BLINK_COMMON_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

// iterations common_wait_for polls before giving up (the limit every caller used before the parameter existed)
#define COMMON_WAIT_DEFAULT 1000000u


[[nodiscard]]
bool common_wait_for(
    const volatile uint32_t *reg,
    uint32_t mask,
    uint32_t value,
    uint32_t countdown
) ;

[[nodiscard]]
size_t common_format_i32(int32_t value, char *buf, size_t cap);

// Appends "<name><value><separator>" to `buf` at `*pos` and moves `*pos` past it: one field of a line
// of text, built the way a log line is. false when it does not fit in `cap` (the separator has to fit
// as well) or an argument is null; the contents of `buf` after `*pos`, and `*pos` itself, are then
// unspecified and the line is to be thrown away. No NUL terminator.
[[nodiscard]]
bool common_format_field(char *buf, size_t cap, size_t *pos, const char *name, int32_t value, char separator);

[[nodiscard]]
uint32_t common_crc32(const uint8_t *data, size_t len);

[[nodiscard]]
uint32_t common_crc32_update(uint32_t crc, const uint8_t *data, size_t len);


[[nodiscard]]
uint32_t common_read_le_u32(const uint8_t *byte, size_t offset);

#endif //BLINK_COMMON_H
