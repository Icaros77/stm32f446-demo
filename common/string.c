//
// Created by ateco on 12/12/2026.
//


#include <string.h>

void *memset(void *dst, const int value, size_t n) {
    unsigned char *p = dst;
    const unsigned char byte = (unsigned char) value;

    while (n--) {
        *p++ = byte;
    }

    return dst;
}