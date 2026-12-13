//
// Created by ateco on 30/11/2026.
//
// Tests for the ring buffer (single producer, single consumer, no locks).
//
// Test naming convention:  test_<function>_<situation>_<what must be true>
//
// Rules these tests define:
//  - the size must be a power of two (1, 2, 4, ...), anything else -> init returns false
//  - head and tail are free-running 32-bit counters: only masked when the array is
//    indexed. count = head - tail, which stays right when the counters wrap past 2^32
//  - all N slots are usable (a buffer of 8 holds 8 bytes)
//  - push on a full buffer returns false and changes nothing (the new byte is dropped)
//  - pop on an empty buffer returns false and leaves *out alone
//  - bytes come out in the order they went in (FIFO)

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "unity.h"
#include "ring_buffer.h"

#define SMALL 8u

static uint8_t storage[1024];
static Ring_Buffer rb;

void setUp(void) {
    memset(storage, 0xEE, sizeof storage);
    memset(&rb, 0, sizeof rb);
}

void tearDown(void) {}

static void init_small(void) {
    TEST_ASSERT_TRUE(ring_buffer_init(&rb, storage, SMALL));
}

static void push_n(uint8_t first, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        TEST_ASSERT_TRUE(ring_buffer_push(&rb, (uint8_t)(first + i)));
    }
}

static void pop_and_expect(uint8_t first, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        uint8_t out = 0x55;
        char msg[32];
        snprintf(msg, sizeof msg, "pop number %u", (unsigned)i);
        TEST_ASSERT_TRUE_MESSAGE(ring_buffer_pop(&rb, &out), msg);
        TEST_ASSERT_EQUAL_HEX8_MESSAGE((uint8_t)(first + i), out, msg);
    }
}

/* ---------------------------------------------------------------- */
/* ring_buffer_init                                                  */
/* ---------------------------------------------------------------- */

void test_init_size_8_returns_true_and_the_buffer_starts_empty(void) {
    TEST_ASSERT_TRUE(ring_buffer_init(&rb, storage, 8));
    TEST_ASSERT_EQUAL_UINT32(0u, ring_buffer_count(&rb));
}

void test_init_every_power_of_two_is_accepted(void) {
    static const uint32_t sizes[] = {1u, 2u, 4u, 8u, 16u, 64u, 256u, 1024u};

    for (uint32_t i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
        char msg[32];
        snprintf(msg, sizeof msg, "size %u", (unsigned)sizes[i]);
        TEST_ASSERT_TRUE_MESSAGE(ring_buffer_init(&rb, storage, sizes[i]), msg);
    }
}

void test_init_sizes_that_are_not_a_power_of_two_are_rejected(void) {
    static const uint32_t sizes[] = {0u, 3u, 5u, 6u, 7u, 9u, 100u, 255u, 257u, 1000u};

    for (uint32_t i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
        char msg[32];
        snprintf(msg, sizeof msg, "size %u", (unsigned)sizes[i]);
        TEST_ASSERT_FALSE_MESSAGE(ring_buffer_init(&rb, storage, sizes[i]), msg);
    }
}

void test_init_on_a_buffer_that_was_in_use_empties_it(void) {
    init_small();
    push_n(1, 5);
    pop_and_expect(1, 3);        // head = 5, tail = 3: both counters are away from 0

    TEST_ASSERT_TRUE(ring_buffer_init(&rb, storage, SMALL));

    uint8_t out = 0x55;
    TEST_ASSERT_EQUAL_UINT32(0u, ring_buffer_count(&rb));
    TEST_ASSERT_FALSE(ring_buffer_pop(&rb, &out));
}

/* ---------------------------------------------------------------- */
/* push and pop: the basics                                          */
/* ---------------------------------------------------------------- */

void test_pop_on_an_empty_buffer_returns_false_and_leaves_out_alone(void) {
    init_small();
    uint8_t out = 0xAB;
    TEST_ASSERT_FALSE(ring_buffer_pop(&rb, &out));
    TEST_ASSERT_EQUAL_HEX8(0xAB, out);
}

void test_push_then_pop_returns_the_same_byte(void) {
    init_small();
    TEST_ASSERT_TRUE(ring_buffer_push(&rb, 0x41));
    pop_and_expect(0x41, 1);
}

void test_pop_returns_the_bytes_in_the_order_they_were_pushed(void) {
    init_small();
    push_n(10, 5);
    pop_and_expect(10, 5);
}

void test_count_follows_the_pushes_and_pops(void) {
    init_small();
    TEST_ASSERT_EQUAL_UINT32(0u, ring_buffer_count(&rb));
    push_n(1, 3);
    TEST_ASSERT_EQUAL_UINT32(3u, ring_buffer_count(&rb));
    pop_and_expect(1, 1);
    TEST_ASSERT_EQUAL_UINT32(2u, ring_buffer_count(&rb));
    pop_and_expect(2, 2);
    TEST_ASSERT_EQUAL_UINT32(0u, ring_buffer_count(&rb));
}

void test_pop_after_everything_was_consumed_returns_false(void) {
    init_small();
    push_n(1, 3);
    pop_and_expect(1, 3);

    uint8_t out = 0xAB;
    TEST_ASSERT_FALSE(ring_buffer_pop(&rb, &out));
    TEST_ASSERT_EQUAL_HEX8(0xAB, out);
}

void test_every_byte_value_survives_the_trip(void) {
    TEST_ASSERT_TRUE(ring_buffer_init(&rb, storage, 256));
    push_n(0, 256);
    pop_and_expect(0, 256);
}

/* ---------------------------------------------------------------- */
/* full buffer                                                       */
/* ---------------------------------------------------------------- */

void test_push_accepts_exactly_as_many_bytes_as_the_size(void) {
    init_small();
    push_n(1, SMALL);                                   // 8 pushes, all true
    TEST_ASSERT_FALSE(ring_buffer_push(&rb, 0x99));     // the 9th is refused
}

void test_count_of_a_full_buffer_is_the_size(void) {
    init_small();
    push_n(1, SMALL);
    TEST_ASSERT_EQUAL_UINT32(SMALL, ring_buffer_count(&rb));
}

void test_push_on_a_full_buffer_keeps_every_stored_byte_and_the_count(void) {
    init_small();
    push_n(10, SMALL);

    TEST_ASSERT_FALSE(ring_buffer_push(&rb, 0xEE));
    TEST_ASSERT_FALSE(ring_buffer_push(&rb, 0xEF));
    TEST_ASSERT_EQUAL_UINT32(SMALL, ring_buffer_count(&rb));

    pop_and_expect(10, SMALL);                          // none of the oldest bytes was overwritten
    TEST_ASSERT_EQUAL_UINT32(0u, ring_buffer_count(&rb));
}

void test_popping_one_byte_from_a_full_buffer_makes_room_for_exactly_one(void) {
    init_small();
    push_n(1, SMALL);
    pop_and_expect(1, 1);

    TEST_ASSERT_TRUE(ring_buffer_push(&rb, 0x77));
    TEST_ASSERT_FALSE(ring_buffer_push(&rb, 0x78));

    pop_and_expect(2, 7);                               // 2..8 are still in order
    pop_and_expect(0x77, 1);                            // then the new one
}

void test_a_buffer_of_size_1_holds_exactly_one_byte(void) {
    TEST_ASSERT_TRUE(ring_buffer_init(&rb, storage, 1));
    TEST_ASSERT_TRUE(ring_buffer_push(&rb, 0x41));
    TEST_ASSERT_FALSE(ring_buffer_push(&rb, 0x42));
    pop_and_expect(0x41, 1);
    TEST_ASSERT_TRUE(ring_buffer_push(&rb, 0x43));
    pop_and_expect(0x43, 1);
}

/* ---------------------------------------------------------------- */
/* wrap-around                                                       */
/* ---------------------------------------------------------------- */

void test_the_array_index_wraps_correctly_over_many_laps(void) {
    TEST_ASSERT_TRUE(ring_buffer_init(&rb, storage, 4));

    uint8_t next = 0;
    for (uint32_t lap = 0; lap < 100; lap++) {          // 3 in, 3 out: 4-slot array, so every lap shifts
        uint8_t first = next;
        push_n(first, 3);
        pop_and_expect(first, 3);
        next = (uint8_t)(next + 3);
    }
    TEST_ASSERT_EQUAL_UINT32(0u, ring_buffer_count(&rb));
}

void test_counters_that_wrap_past_2_to_the_32_still_give_the_right_count_and_order(void) {
    init_small();
    rb.head = 0xFFFFFFFEu;       // two pushes from the wrap
    rb.tail = 0xFFFFFFFEu;

    push_n(1, 4);                // head goes 0xFFFFFFFE -> 2

    TEST_ASSERT_EQUAL_UINT32(4u, ring_buffer_count(&rb));
    pop_and_expect(1, 4);
    TEST_ASSERT_EQUAL_UINT32(0u, ring_buffer_count(&rb));
}

void test_a_full_buffer_across_the_counter_wrap_is_still_full_not_empty(void) {
    init_small();
    rb.head = 0xFFFFFFFFu;
    rb.tail = 0xFFFFFFFFu;

    push_n(1, SMALL);            // head wraps to 7

    TEST_ASSERT_EQUAL_UINT32(SMALL, ring_buffer_count(&rb));
    TEST_ASSERT_FALSE(ring_buffer_push(&rb, 0x99));
    pop_and_expect(1, SMALL);
}

void test_an_empty_buffer_with_the_counters_at_the_maximum_is_empty(void) {
    init_small();
    rb.head = 0xFFFFFFFFu;
    rb.tail = 0xFFFFFFFFu;

    uint8_t out = 0xAB;
    TEST_ASSERT_EQUAL_UINT32(0u, ring_buffer_count(&rb));
    TEST_ASSERT_FALSE(ring_buffer_pop(&rb, &out));
}

/* ---------------------------------------------------------------- */
/* many operations against a simple model                            */
/* ---------------------------------------------------------------- */

void test_20000_pseudo_random_pushes_and_pops_match_a_simple_model(void) {
    init_small();

    uint8_t model[SMALL];       // oldest first
    uint32_t model_count = 0;
    uint32_t seed = 12345u;     // fixed: the test is the same on every run
    uint8_t next_byte = 0;

    for (uint32_t step = 0; step < 20000; step++) {
        seed = seed * 1664525u + 1013904223u;
        bool do_push = ((seed >> 16) & 1u) != 0;
        char msg[40];
        snprintf(msg, sizeof msg, "step %u", (unsigned)step);

        if (do_push) {
            bool expected = model_count < SMALL;
            TEST_ASSERT_EQUAL_MESSAGE(expected, ring_buffer_push(&rb, next_byte), msg);
            if (expected) {
                model[model_count++] = next_byte;
            }
            next_byte++;
        } else {
            uint8_t out = 0xAB;
            bool expected = model_count > 0;
            TEST_ASSERT_EQUAL_MESSAGE(expected, ring_buffer_pop(&rb, &out), msg);
            if (expected) {
                TEST_ASSERT_EQUAL_HEX8_MESSAGE(model[0], out, msg);
                memmove(model, model + 1, --model_count);
            } else {
                TEST_ASSERT_EQUAL_HEX8_MESSAGE(0xAB, out, msg);
            }
        }
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(model_count, ring_buffer_count(&rb), msg);
    }
}

/* ---- peek and consume: reading a run without copying it ---- */

// puts `n` bytes in (values 1, 2, 3, ...) and takes `taken` of them out again
static void fill_and_take(const uint32_t n, const uint32_t taken) {
    for (uint32_t i = 0u; i < n; i++) {
        TEST_ASSERT_TRUE(ring_buffer_push(&rb, (uint8_t)(i + 1u)));
    }
    for (uint32_t i = 0u; i < taken; i++) {
        uint8_t discard;
        TEST_ASSERT_TRUE(ring_buffer_pop(&rb, &discard));
    }
}

void test_peek_of_an_empty_ring_is_zero_and_leaves_the_pointer_alone(void) {
    init_small();
    const uint8_t *run = (const uint8_t *)0x1234;

    TEST_ASSERT_EQUAL_UINT32(0u, ring_buffer_peek(&rb, &run));
    TEST_ASSERT_EQUAL_PTR((const uint8_t *)0x1234, run);
}

void test_peek_points_at_the_oldest_byte_and_gives_everything_when_nothing_wraps(void) {
    init_small();
    fill_and_take(5u, 0u);
    const uint8_t *run = nullptr;

    TEST_ASSERT_EQUAL_UINT32(5u, ring_buffer_peek(&rb, &run));
    TEST_ASSERT_EQUAL_PTR(&storage[0], run);
    TEST_ASSERT_EQUAL_UINT8(1u, run[0]);
    TEST_ASSERT_EQUAL_UINT8(5u, run[4]);
}

void test_peek_does_not_take_anything(void) {
    init_small();
    fill_and_take(3u, 0u);
    const uint8_t *run = nullptr;

    (void)ring_buffer_peek(&rb, &run);
    (void)ring_buffer_peek(&rb, &run);

    TEST_ASSERT_EQUAL_UINT32(3u, ring_buffer_count(&rb));
}

void test_peek_stops_at_the_end_of_the_storage_when_the_data_wraps(void) {
    init_small();
    fill_and_take(6u, 6u);          // the next byte goes in at slot 6
    fill_and_take(5u, 0u);          // slots 6, 7, then 0, 1, 2
    const uint8_t *run = nullptr;

    TEST_ASSERT_EQUAL_UINT32(2u, ring_buffer_peek(&rb, &run));          // slots 6 and 7 only
    TEST_ASSERT_EQUAL_PTR(&storage[6], run);
    TEST_ASSERT_EQUAL_UINT32(5u, ring_buffer_count(&rb));
}

void test_peek_of_a_full_ring_that_starts_at_slot_zero_gives_all_of_it(void) {
    init_small();
    fill_and_take(SMALL, 0u);
    const uint8_t *run = nullptr;

    TEST_ASSERT_EQUAL_UINT32(SMALL, ring_buffer_peek(&rb, &run));
}

void test_consume_drops_the_oldest_bytes_and_the_next_peek_starts_after_them(void) {
    init_small();
    fill_and_take(5u, 0u);
    const uint8_t *run = nullptr;

    TEST_ASSERT_TRUE(ring_buffer_consume(&rb, 2u));

    TEST_ASSERT_EQUAL_UINT32(3u, ring_buffer_count(&rb));
    TEST_ASSERT_EQUAL_UINT32(3u, ring_buffer_peek(&rb, &run));
    TEST_ASSERT_EQUAL_UINT8(3u, run[0]);
}

void test_consume_of_more_than_there_is_is_refused_and_drops_nothing(void) {
    init_small();
    fill_and_take(3u, 0u);

    TEST_ASSERT_FALSE(ring_buffer_consume(&rb, 4u));

    TEST_ASSERT_EQUAL_UINT32(3u, ring_buffer_count(&rb));
}

void test_consume_of_exactly_everything_empties_the_ring(void) {
    init_small();
    fill_and_take(SMALL, 0u);

    TEST_ASSERT_TRUE(ring_buffer_consume(&rb, SMALL));

    TEST_ASSERT_EQUAL_UINT32(0u, ring_buffer_count(&rb));
}

void test_consume_of_zero_changes_nothing(void) {
    init_small();
    fill_and_take(3u, 0u);

    TEST_ASSERT_TRUE(ring_buffer_consume(&rb, 0u));

    TEST_ASSERT_EQUAL_UINT32(3u, ring_buffer_count(&rb));
}

void test_peek_and_consume_walk_a_wrapped_ring_in_two_pieces(void) {
    init_small();
    fill_and_take(6u, 6u);
    fill_and_take(5u, 0u);          // 1..5 in slots 6, 7, 0, 1, 2
    const uint8_t *run = nullptr;

    uint32_t first = ring_buffer_peek(&rb, &run);
    TEST_ASSERT_EQUAL_UINT32(2u, first);
    TEST_ASSERT_EQUAL_UINT8(1u, run[0]);
    TEST_ASSERT_EQUAL_UINT8(2u, run[1]);
    TEST_ASSERT_TRUE(ring_buffer_consume(&rb, first));

    uint32_t second = ring_buffer_peek(&rb, &run);
    TEST_ASSERT_EQUAL_UINT32(3u, second);
    TEST_ASSERT_EQUAL_PTR(&storage[0], run);
    TEST_ASSERT_EQUAL_UINT8(3u, run[0]);
    TEST_ASSERT_EQUAL_UINT8(5u, run[2]);
    TEST_ASSERT_TRUE(ring_buffer_consume(&rb, second));

    TEST_ASSERT_EQUAL_UINT32(0u, ring_buffer_count(&rb));
}

void test_peek_after_the_counters_pass_2_to_the_32_still_finds_the_right_slot(void) {
    init_small();
    atomic_store(&rb.head, 0xFFFFFFFEu);            // free-running counters, about to wrap
    atomic_store(&rb.tail, 0xFFFFFFFEu);
    for (uint8_t i = 1u; i <= 4u; i++) {
        TEST_ASSERT_TRUE(ring_buffer_push(&rb, i));
    }
    const uint8_t *run = nullptr;

    // 0xFFFFFFFE & 7 = 6: slots 6 and 7, then 0 and 1 after the counters wrap
    TEST_ASSERT_EQUAL_UINT32(2u, ring_buffer_peek(&rb, &run));
    TEST_ASSERT_EQUAL_PTR(&storage[6], run);
    TEST_ASSERT_TRUE(ring_buffer_consume(&rb, 2u));
    TEST_ASSERT_EQUAL_UINT32(2u, ring_buffer_peek(&rb, &run));
    TEST_ASSERT_EQUAL_PTR(&storage[0], run);
    TEST_ASSERT_EQUAL_UINT8(3u, run[0]);
}

int main(void) {
    UNITY_BEGIN();

    RUN_TEST(test_init_size_8_returns_true_and_the_buffer_starts_empty);
    RUN_TEST(test_init_every_power_of_two_is_accepted);
    RUN_TEST(test_init_sizes_that_are_not_a_power_of_two_are_rejected);
    RUN_TEST(test_init_on_a_buffer_that_was_in_use_empties_it);

    RUN_TEST(test_pop_on_an_empty_buffer_returns_false_and_leaves_out_alone);
    RUN_TEST(test_push_then_pop_returns_the_same_byte);
    RUN_TEST(test_pop_returns_the_bytes_in_the_order_they_were_pushed);
    RUN_TEST(test_count_follows_the_pushes_and_pops);
    RUN_TEST(test_pop_after_everything_was_consumed_returns_false);
    RUN_TEST(test_every_byte_value_survives_the_trip);

    RUN_TEST(test_push_accepts_exactly_as_many_bytes_as_the_size);
    RUN_TEST(test_count_of_a_full_buffer_is_the_size);
    RUN_TEST(test_push_on_a_full_buffer_keeps_every_stored_byte_and_the_count);
    RUN_TEST(test_popping_one_byte_from_a_full_buffer_makes_room_for_exactly_one);
    RUN_TEST(test_a_buffer_of_size_1_holds_exactly_one_byte);

    RUN_TEST(test_the_array_index_wraps_correctly_over_many_laps);
    RUN_TEST(test_counters_that_wrap_past_2_to_the_32_still_give_the_right_count_and_order);
    RUN_TEST(test_a_full_buffer_across_the_counter_wrap_is_still_full_not_empty);
    RUN_TEST(test_an_empty_buffer_with_the_counters_at_the_maximum_is_empty);

    RUN_TEST(test_20000_pseudo_random_pushes_and_pops_match_a_simple_model);

    RUN_TEST(test_peek_of_an_empty_ring_is_zero_and_leaves_the_pointer_alone);
    RUN_TEST(test_peek_points_at_the_oldest_byte_and_gives_everything_when_nothing_wraps);
    RUN_TEST(test_peek_does_not_take_anything);
    RUN_TEST(test_peek_stops_at_the_end_of_the_storage_when_the_data_wraps);
    RUN_TEST(test_peek_of_a_full_ring_that_starts_at_slot_zero_gives_all_of_it);
    RUN_TEST(test_consume_drops_the_oldest_bytes_and_the_next_peek_starts_after_them);
    RUN_TEST(test_consume_of_more_than_there_is_is_refused_and_drops_nothing);
    RUN_TEST(test_consume_of_exactly_everything_empties_the_ring);
    RUN_TEST(test_consume_of_zero_changes_nothing);
    RUN_TEST(test_peek_and_consume_walk_a_wrapped_ring_in_two_pieces);
    RUN_TEST(test_peek_after_the_counters_pass_2_to_the_32_still_finds_the_right_slot);

    return UNITY_END();
}
