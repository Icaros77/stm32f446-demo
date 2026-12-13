//
// Created by ateco on 24/11/2026.
//

#ifndef C_TUT_I_ASSERT_H
#define C_TUT_I_ASSERT_H

[[noreturn]]
void assert_failed(const char *file, int line);

#define ASSERT(cond)                            \
    do {                                        \
        if (!(cond)) {                          \
            assert_failed(__FILE__, __LINE__);  \
        }                                       \
    } while(0)

#endif //C_TUT_I_ASSERT_H
