//
// Created by ateco on 24/11/2026.
//

#include "i_assert.h"

void assert_failed(const char *file, int line) {
    (void)file; (void)line;

    for (;;) {}
}