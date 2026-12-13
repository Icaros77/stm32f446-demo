//
// Created by ateco on 24/11/2026.
//

#ifndef BLINK_TEST_UTILS_H
#define BLINK_TEST_UTILS_H


#include <stdint.h>
#include <stdio.h>
#include <setjmp.h>
#include <stdbool.h>

#define CHECK_PRINT_ERR(actual, a_, e_)                 \
    do {                                                \
        printf("%s:%d: %s = 0x%08X, expected 0x%08X\n", \
            __FILE__, __LINE__, #actual, a_, e_         \
        );                                              \
    } while (0)


#define CHECK_EQ_INT(actual, expected)                            \
    do {                                                          \
        int a_ = (actual), e_ = (expected);                  \
        if (a_ != e_) {                                           \
            CHECK_PRINT_ERR(actual, (unsigned)a_, (unsigned)e_); \
            failures++;                                           \
        }                                                         \
    } while (0)

#define CHECK_EQ_U32(actual, expected)                            \
    do {                                                          \
        uint32_t a_ = (actual), e_ = (expected);                  \
        if (a_ != e_) {                                           \
            CHECK_PRINT_ERR(actual, (unsigned)a_, (unsigned)e_); \
            failures++;                                           \
        }                                                         \
    } while (0)

#define CHECK_BOOL(actual, expected)           \
    do {                                        \
        bool a_ = (actual), e_ = (expected);    \
        if (a_ != e_) {                         \
            CHECK_PRINT_ERR(actual, (unsigned)a_, (unsigned)e_);   \
            failures++;                         \
        }                                       \
    } while (0)


// a test file must define:
// static int failures = 0;
// static jmp_buf assert_jump;
// otherwise this macro won't work
#define EXPECT_ASSERT(call)                                                         \
    do {                                                                            \
        if (setjmp(assert_jump) == 0) {                                             \
            call;                                                                   \
            printf("%s:%d: expected an assert from %s\n", __FILE__, __LINE__, #call); \
            failures++;                                                             \
        }                                                                           \
    } while (0)


// Must define bool expecting_assert = false;
#define EXPECT_ASSERT_CALLED(call)                                           \
      do {                                                              \
          jmp_buf saved_;                                               \
          memcpy(saved_, Unity.AbortFrame, sizeof(saved_));             \
          expecting_assert = true;                                      \
          bool fired_ = true;                                           \
          if (TEST_PROTECT()) {                                         \
              call;                                                     \
              fired_ = false;      /* reached only if no ASSERT fired */\
          }                                                             \
          expecting_assert = false;                                     \
          memcpy(Unity.AbortFrame, saved_, sizeof(saved_));             \
          TEST_ASSERT_TRUE_MESSAGE(fired_, "expected an ASSERT from " #call); \
      } while (0)


#endif //BLINK_TEST_UTILS_H
