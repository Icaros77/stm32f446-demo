//
// Created by ateco on 29/11/2026.
//
// Test naming convention:  test_<function>_<situation>_<what must be true>
//
// Bit values are written as literals worked out by hand from the reference
// manual (CFSR layout: MemManage byte 7:0, BusFault byte 15:8, UsageFault
// 31:16), on purpose: they do not use the SCB_* macros the code uses, so a
// wrong macro cannot hide in both places.
//
// The four "board_*" tests use the exact register values we read on the real
// STM32F446 for each deliberate fault.

#include <stdio.h>
#include <string.h>

#include "unity.h"
#include "fault.h"

static ErrorFrame frame_out;
static ErrorFrameStatus status_out;
static uint32_t stacked[8];

void setUp(void) {
    memset(&frame_out, 0, sizeof frame_out);
    memset(&status_out, 0, sizeof status_out);
    memset(stacked, 0, sizeof stacked);
}

void tearDown(void) {}

static void capture(uint32_t cfsr, uint32_t hfsr, uint32_t mmfar, uint32_t bfar, uint32_t icsr) {
    fault_capture(&frame_out, &status_out, stacked, cfsr, hfsr, mmfar, bfar, icsr);
}

/* ------------------------------------------------------------------ */
/* fault_cause: decode CFSR/HFSR into a text                           */
/*                                                                     */
/* Rules these tests define:                                           */
/*  - the lowest set CAUSE bit of CFSR wins                            */
/*  - the *VALID bits (BFARVALID, MMARVALID) are not causes; they add   */
/*    ", valid addr" only to the data fault they belong to:            */
/*    PRECISERR + BFARVALID, DACCVIOL + MMARVALID                      */
/*  - HFSR.FORCED only matters when CFSR has no cause                  */
/* ------------------------------------------------------------------ */

typedef struct {
    uint32_t cfsr;
    uint32_t hfsr;
    const char *expected;
} cause_case_t;

// One row per cause bit, each bit worked out by hand.
static const cause_case_t single_bit_cases[] = {
    {0x00000001u, 0, "instruction access violation"},   // MMFSR bit 0  IACCVIOL
    {0x00000002u, 0, "data access violation"},          // MMFSR bit 1  DACCVIOL
    {0x00000100u, 0, "instruction bus error"},          // BFSR  bit 8  IBUSERR
    {0x00000200u, 0, "precise data bus error"},         // BFSR  bit 9  PRECISERR
    {0x00000400u, 0, "imprecise data bus error"},       // BFSR  bit 10 IMPRECISERR
    {0x00010000u, 0, "undefined instruction"},          // UFSR  bit 0  UNDEFINSTR
    {0x00020000u, 0, "invalid state"},                  // UFSR  bit 1  INVSTATE
    {0x00040000u, 0, "invalid PC load"},                // UFSR  bit 2  INVPC
    {0x00080000u, 0, "no coprocessor"},                 // UFSR  bit 3  NOCP
    {0x01000000u, 0, "unaligned access"},               // UFSR  bit 8  UNALIGNED
    {0x02000000u, 0, "divide by zero"},                 // UFSR  bit 9  DIVBYZERO
};

void test_fault_cause_each_single_cause_bit_gives_its_own_text(void) {
    for (uint32_t i = 0; i < sizeof single_bit_cases / sizeof single_bit_cases[0]; i++) {
        char msg[48];
        snprintf(msg, sizeof msg, "row %u, cfsr 0x%08X", (unsigned)i, (unsigned)single_bit_cases[i].cfsr);
        TEST_ASSERT_EQUAL_STRING_MESSAGE(
            single_bit_cases[i].expected,
            fault_cause(single_bit_cases[i].cfsr, single_bit_cases[i].hfsr),
            msg);
    }
}

void test_fault_cause_board_bus_fault_read_of_0x30000000(void) {
    // BFARVALID (bit 15) + PRECISERR (bit 9), read from the board
    TEST_ASSERT_EQUAL_STRING("precise data bus error, valid addr", fault_cause(0x00008200u, 0x00000000u));
}

void test_fault_cause_board_bus_fault_through_hardfault_with_forced(void) {
    TEST_ASSERT_EQUAL_STRING("precise data bus error, valid addr", fault_cause(0x00008200u, 0x40000000u));
}

void test_fault_cause_board_invalid_state_ignores_forced_when_cfsr_has_a_cause(void) {
    TEST_ASSERT_EQUAL_STRING("invalid state", fault_cause(0x00020000u, 0x40000000u));
}

void test_fault_cause_board_divide_by_zero_ignores_forced_when_cfsr_has_a_cause(void) {
    TEST_ASSERT_EQUAL_STRING("divide by zero", fault_cause(0x02000000u, 0x40000000u));
}

void test_fault_cause_board_undefined_instruction_ignores_forced_when_cfsr_has_a_cause(void) {
    TEST_ASSERT_EQUAL_STRING("undefined instruction", fault_cause(0x00010000u, 0x40000000u));
}

void test_fault_cause_nothing_set_says_no_fault_flags(void) {
    TEST_ASSERT_EQUAL_STRING("no fault flags", fault_cause(0, 0));
}

void test_fault_cause_forced_alone_says_forced_without_status(void) {
    // HFSR bit 30 with an empty CFSR: escalated, but nothing says from what
    TEST_ASSERT_EQUAL_STRING("forced hard fault, no status", fault_cause(0, 0x40000000u));
}

void test_fault_cause_vector_table_read_error(void) {
    // HFSR bit 1 VECTTBL
    TEST_ASSERT_EQUAL_STRING("vector table read error", fault_cause(0, 0x00000002u));
}

void test_fault_cause_bfarvalid_alone_is_not_a_cause(void) {
    TEST_ASSERT_EQUAL_STRING("unknown fault status", fault_cause(0x00008000u, 0));
}

void test_fault_cause_mmarvalid_alone_is_not_a_cause(void) {
    TEST_ASSERT_EQUAL_STRING("unknown fault status", fault_cause(0x00000080u, 0));
}

void test_fault_cause_reserved_bit_is_unknown_not_a_wrong_name(void) {
    // CFSR bit 20 is reserved
    TEST_ASSERT_EQUAL_STRING("unknown fault status", fault_cause(0x00100000u, 0));
}

void test_fault_cause_two_causes_lowest_bit_wins_bus_before_usage(void) {
    // IMPRECISERR (bit 10) and DIVBYZERO (bit 25)
    TEST_ASSERT_EQUAL_STRING("imprecise data bus error", fault_cause(0x02000400u, 0));
}

void test_fault_cause_two_causes_lowest_bit_wins_memmanage_before_usage(void) {
    // DACCVIOL (bit 1) and UNDEFINSTR (bit 16)
    TEST_ASSERT_EQUAL_STRING("data access violation", fault_cause(0x00010002u, 0));
}

void test_fault_cause_valid_bit_next_to_a_cause_still_names_the_cause(void) {
    // BFARVALID (bit 15) is above PRECISERR (bit 9) but also below UNDEFINSTR:
    // the valid bit must not hide or replace the cause
    TEST_ASSERT_EQUAL_STRING("undefined instruction", fault_cause(0x00018000u, 0));
}

void test_fault_cause_precise_bus_error_without_bfarvalid_has_no_suffix(void) {
    TEST_ASSERT_EQUAL_STRING("precise data bus error", fault_cause(0x00000200u, 0));
}

void test_fault_cause_data_access_violation_with_mmarvalid_gets_the_suffix(void) {
    // MMARVALID (bit 7) + DACCVIOL (bit 1)
    TEST_ASSERT_EQUAL_STRING("data access violation, valid addr", fault_cause(0x00000082u, 0));
}

void test_fault_cause_precise_bus_error_with_only_mmarvalid_has_no_suffix(void) {
    // the flag of the other fault family must not count
    TEST_ASSERT_EQUAL_STRING("precise data bus error", fault_cause(0x00000280u, 0));
}

void test_fault_cause_data_access_violation_with_only_bfarvalid_has_no_suffix(void) {
    TEST_ASSERT_EQUAL_STRING("data access violation", fault_cause(0x00008002u, 0));
}

void test_fault_cause_imprecise_bus_error_never_gets_the_suffix(void) {
    // the address of an imprecise error is not known, even if BFARVALID is set
    TEST_ASSERT_EQUAL_STRING("imprecise data bus error", fault_cause(0x00008400u, 0));
}

void test_fault_cause_instruction_bus_error_never_gets_the_suffix(void) {
    TEST_ASSERT_EQUAL_STRING("instruction bus error", fault_cause(0x00008100u, 0));
}

void test_fault_cause_instruction_access_violation_never_gets_the_suffix(void) {
    TEST_ASSERT_EQUAL_STRING("instruction access violation", fault_cause(0x00000081u, 0));
}

/* ------------------------------------------------------------------ */
/* fault_capture: copy the frame and the status, with the valid bits   */
/* ------------------------------------------------------------------ */

void test_fault_capture_copies_the_eight_stacked_words_in_order(void) {
    for (uint32_t i = 0; i < 8; i++) {
        stacked[i] = 0x11110000u + i;       // all different, so a swapped pair shows
    }
    capture(0, 0, 0, 0, 0);

    TEST_ASSERT_EQUAL_HEX32(0x11110000u, frame_out.r0);
    TEST_ASSERT_EQUAL_HEX32(0x11110001u, frame_out.r1);
    TEST_ASSERT_EQUAL_HEX32(0x11110002u, frame_out.r2);
    TEST_ASSERT_EQUAL_HEX32(0x11110003u, frame_out.r3);
    TEST_ASSERT_EQUAL_HEX32(0x11110004u, frame_out.r12);
    TEST_ASSERT_EQUAL_HEX32(0x11110005u, frame_out.lr);
    TEST_ASSERT_EQUAL_HEX32(0x11110006u, frame_out.pc);
    TEST_ASSERT_EQUAL_HEX32(0x11110007u, frame_out.xpsr);
}

void test_fault_capture_board_frame_of_the_bus_fault(void) {
    // the frame read on the board for the read of 0x30000000
    uint32_t board[8] = {0x0, 0xc, 0x8, 0x30000000u, 0x0, 0x0800013du, 0x080000acu, 0x61000200u};
    memcpy(stacked, board, sizeof board);
    capture(0x00008200u, 0, 0, 0x30000000u, 0x5);

    TEST_ASSERT_EQUAL_HEX32(0x30000000u, frame_out.r3);
    TEST_ASSERT_EQUAL_HEX32(0x0800013du, frame_out.lr);
    TEST_ASSERT_EQUAL_HEX32(0x080000acu, frame_out.pc);
    TEST_ASSERT_EQUAL_HEX32(0x61000200u, frame_out.xpsr);
}

void test_fault_capture_stores_cfsr_and_hfsr_unchanged(void) {
    capture(0x00020000u, 0x40000000u, 0, 0, 0);
    TEST_ASSERT_EQUAL_HEX32(0x00020000u, status_out.cfsr);
    TEST_ASSERT_EQUAL_HEX32(0x40000000u, status_out.hfsr);
}

void test_fault_capture_bfar_is_stored_when_bfarvalid_is_set(void) {
    capture(0x00008200u, 0, 0, 0x30000000u, 0);
    TEST_ASSERT_EQUAL_HEX32(0x30000000u, status_out.bfar);
}

void test_fault_capture_bfar_is_ignored_when_bfarvalid_is_clear(void) {
    capture(0x00020000u, 0, 0, 0xE000ED38u, 0);   // the junk we saw on the board
    TEST_ASSERT_EQUAL_HEX32(0, status_out.bfar);
}

void test_fault_capture_mmfar_is_stored_when_mmarvalid_is_set(void) {
    capture(0x00000082u, 0, 0x20000100u, 0, 0);   // MMARVALID (bit 7) + DACCVIOL (bit 1)
    TEST_ASSERT_EQUAL_HEX32(0x20000100u, status_out.mmfar);
}

void test_fault_capture_mmfar_is_ignored_when_mmarvalid_is_clear(void) {
    capture(0x00020000u, 0, 0xE000ED34u, 0, 0);
    TEST_ASSERT_EQUAL_HEX32(0, status_out.mmfar);
}

void test_fault_capture_bfarvalid_does_not_unlock_mmfar(void) {
    capture(0x00008200u, 0, 0xDEADBEEFu, 0x30000000u, 0);
    TEST_ASSERT_EQUAL_HEX32(0, status_out.mmfar);
}

void test_fault_capture_mmarvalid_does_not_unlock_bfar(void) {
    capture(0x00000082u, 0, 0x20000100u, 0xDEADBEEFu, 0);
    TEST_ASSERT_EQUAL_HEX32(0, status_out.bfar);
}

void test_fault_capture_icsr_keeps_only_the_exception_number_bits(void) {
    capture(0, 0, 0, 0, 0xFFFFFFFFu);
    TEST_ASSERT_EQUAL_HEX32(0x1FFu, status_out.icsr);   // VECTACTIVE is bits 8:0
}

void test_fault_capture_icsr_other_flags_do_not_leak_into_the_number(void) {
    capture(0, 0, 0, 0, 0x00000805u);   // RETTOBASE (bit 11) + exception 5
    TEST_ASSERT_EQUAL_HEX32(5u, status_out.icsr);
}

/* ------------------------------------------------------------------ */
/* fault_capture: name of the handler that ran (from ICSR)             */
/* ------------------------------------------------------------------ */

typedef struct {
    uint32_t icsr;
    const char *expected;
} handler_case_t;

static const handler_case_t handler_cases[] = {
    {3, "hard_fault_handler"},
    {4, "mem_manage_handler"},
    {5, "bus_fault_handler"},
    {6, "usage_fault_handler"},
    {0x00000805u, "bus_fault_handler"},   // other ICSR bits must not change the name
    {0, "N/A"},                           // thread mode: no exception active
    {2, "N/A"},                           // NMI is not one of ours
    {7, "N/A"},
    {15, "N/A"},                          // SysTick
    {0x1FF, "N/A"},
};

void test_fault_capture_handler_name_follows_the_exception_number(void) {
    for (uint32_t i = 0; i < sizeof handler_cases / sizeof handler_cases[0]; i++) {
        char msg[48];
        snprintf(msg, sizeof msg, "row %u, icsr 0x%X", (unsigned)i, (unsigned)handler_cases[i].icsr);
        memset(&status_out, 0, sizeof status_out);
        capture(0, 0, 0, 0, handler_cases[i].icsr);
        TEST_ASSERT_EQUAL_STRING_MESSAGE(handler_cases[i].expected, status_out.err_handler, msg);
    }
}

void test_fault_capture_handler_name_overwrites_leftover_garbage_and_is_terminated(void) {
    memset(status_out.err_handler, 'X', sizeof status_out.err_handler);   // no NUL anywhere
    capture(0, 0, 0, 0, 3);
    TEST_ASSERT_EQUAL_STRING("hard_fault_handler", status_out.err_handler);
}

void test_fault_capture_shorter_name_after_a_longer_one_reads_clean(void) {
    capture(0, 0, 0, 0, 6);   // "usage_fault_handler" (the longest)
    capture(0, 0, 0, 0, 0);   // "N/A"
    TEST_ASSERT_EQUAL_STRING("N/A", status_out.err_handler);
}

int main(void) {
    UNITY_BEGIN();

    RUN_TEST(test_fault_cause_each_single_cause_bit_gives_its_own_text);
    RUN_TEST(test_fault_cause_board_bus_fault_read_of_0x30000000);
    RUN_TEST(test_fault_cause_board_bus_fault_through_hardfault_with_forced);
    RUN_TEST(test_fault_cause_board_invalid_state_ignores_forced_when_cfsr_has_a_cause);
    RUN_TEST(test_fault_cause_board_divide_by_zero_ignores_forced_when_cfsr_has_a_cause);
    RUN_TEST(test_fault_cause_board_undefined_instruction_ignores_forced_when_cfsr_has_a_cause);
    RUN_TEST(test_fault_cause_nothing_set_says_no_fault_flags);
    RUN_TEST(test_fault_cause_forced_alone_says_forced_without_status);
    RUN_TEST(test_fault_cause_vector_table_read_error);
    RUN_TEST(test_fault_cause_bfarvalid_alone_is_not_a_cause);
    RUN_TEST(test_fault_cause_mmarvalid_alone_is_not_a_cause);
    RUN_TEST(test_fault_cause_reserved_bit_is_unknown_not_a_wrong_name);
    RUN_TEST(test_fault_cause_two_causes_lowest_bit_wins_bus_before_usage);
    RUN_TEST(test_fault_cause_two_causes_lowest_bit_wins_memmanage_before_usage);
    RUN_TEST(test_fault_cause_valid_bit_next_to_a_cause_still_names_the_cause);
    RUN_TEST(test_fault_cause_precise_bus_error_without_bfarvalid_has_no_suffix);
    RUN_TEST(test_fault_cause_data_access_violation_with_mmarvalid_gets_the_suffix);
    RUN_TEST(test_fault_cause_precise_bus_error_with_only_mmarvalid_has_no_suffix);
    RUN_TEST(test_fault_cause_data_access_violation_with_only_bfarvalid_has_no_suffix);
    RUN_TEST(test_fault_cause_imprecise_bus_error_never_gets_the_suffix);
    RUN_TEST(test_fault_cause_instruction_bus_error_never_gets_the_suffix);
    RUN_TEST(test_fault_cause_instruction_access_violation_never_gets_the_suffix);

    RUN_TEST(test_fault_capture_copies_the_eight_stacked_words_in_order);
    RUN_TEST(test_fault_capture_board_frame_of_the_bus_fault);
    RUN_TEST(test_fault_capture_stores_cfsr_and_hfsr_unchanged);
    RUN_TEST(test_fault_capture_bfar_is_stored_when_bfarvalid_is_set);
    RUN_TEST(test_fault_capture_bfar_is_ignored_when_bfarvalid_is_clear);
    RUN_TEST(test_fault_capture_mmfar_is_stored_when_mmarvalid_is_set);
    RUN_TEST(test_fault_capture_mmfar_is_ignored_when_mmarvalid_is_clear);
    RUN_TEST(test_fault_capture_bfarvalid_does_not_unlock_mmfar);
    RUN_TEST(test_fault_capture_mmarvalid_does_not_unlock_bfar);
    RUN_TEST(test_fault_capture_icsr_keeps_only_the_exception_number_bits);
    RUN_TEST(test_fault_capture_icsr_other_flags_do_not_leak_into_the_number);

    RUN_TEST(test_fault_capture_handler_name_follows_the_exception_number);
    RUN_TEST(test_fault_capture_handler_name_overwrites_leftover_garbage_and_is_terminated);
    RUN_TEST(test_fault_capture_shorter_name_after_a_longer_one_reads_clean);

    return UNITY_END();
}
