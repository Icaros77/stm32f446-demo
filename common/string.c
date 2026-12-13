//
// Created by ateco on 12/12/2026.
//


#include <stddef.h>

// The compiler calls memset by name (to clear a struct, to zero-initialise an array), also in a
// freestanding build with no C library. <string.h> is not one of the freestanding headers, so
// the prototype is written here instead of included.
void *memset(void *dst, int value, size_t n);

void *memset(void *dst, const int value, size_t n) {
    unsigned char *p = dst;
    const unsigned char byte = (unsigned char) value;

    while (n--) {
        *p++ = byte;
    }

    return dst;
}