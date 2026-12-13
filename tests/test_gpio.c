//
// Created by ateco on 24/11/2026.
//
// Test naming convention:  test_<function>_<situation>_<what must be true>
// Read each name as a sentence; the failure line in the output should be
// enough to tell you what broke without opening the file.
//
// Register values written as literals (0xFFFEFFFF ...) are worked out by hand
// from the reference manual on purpose: they are independent of the macros
// used by the code, so a wrong macro cannot hide in both places.

#include <stdbool.h>
#include <string.h>

#include "unity.h"
#include "stm32f4xx.h"
#include "gpio.h"

static GPIO_TypeDef gpio;

static bool expecting_assert = false;

void setUp(void) {
    gpio = (GPIO_TypeDef){0};
}

void tearDown(void) {}

// Called by ASSERT() inside the code under test.
void assert_failed(const char *file, int line) {
    (void)file; (void)line;
    if (expecting_assert) {
        TEST_ABORT();                                   // jump out of the code under test
    }
    TEST_FAIL_MESSAGE("unexpected ASSERT fired");       // an assert nobody expected fails the test
}

// Passes only if ASSERT fired inside 'call'.
#define EXPECT_ASSERT(call)                                                 \
    do {                                                                    \
        jmp_buf saved_;                                                     \
        memcpy(saved_, Unity.AbortFrame, sizeof(saved_));                   \
        expecting_assert = true;                                            \
        bool fired_ = true;                                                 \
        if (TEST_PROTECT()) {                                               \
            call;                                                           \
            fired_ = false;                                                 \
        }                                                                   \
        expecting_assert = false;                                           \
        memcpy(Unity.AbortFrame, saved_, sizeof(saved_));                   \
        TEST_ASSERT_TRUE_MESSAGE(fired_, "expected an ASSERT from " #call); \
    } while (0)

// Starting point for the alternate-function tests: every bit set, so a function
// that only sets bits (|=) and forgets to clear the old value is caught.
static void fill_with_ones(void) {
    gpio.MODER   = 0xFFFFFFFFu;
    gpio.AFR[0]  = 0xFFFFFFFFu;
    gpio.AFR[1]  = 0xFFFFFFFFu;
}


/* ---------------------------------------------------------------- */
/* gpio_set_output                                                   */
/* ---------------------------------------------------------------- */

static void test_set_output_pin_5_sets_only_that_pins_mode_to_output(void) {
    gpio.MODER = 0xFFFFFFFFu;

    gpio_set_output(&gpio, 5);

    // bits 11:10 = 01, everything else untouched
    TEST_ASSERT_EQUAL_HEX32(0xFFFFF7FFu, gpio.MODER);
}

static void test_set_output_pin_16_asserts_and_leaves_moder_alone(void) {
    EXPECT_ASSERT(gpio_set_output(&gpio, 16));

    TEST_ASSERT_EQUAL_HEX32(0u, gpio.MODER);
}


/* ---------------------------------------------------------------- */
/* gpio_write                                                        */
/* ---------------------------------------------------------------- */

static void test_write_on_writes_the_set_half_of_bsrr(void) {
    gpio_write(&gpio, 5, true);

    TEST_ASSERT_EQUAL_HEX32(1u << 5, gpio.BSRR);
}

static void test_write_off_writes_the_reset_half_of_bsrr(void) {
    gpio_write(&gpio, 5, false);

    TEST_ASSERT_EQUAL_HEX32(1u << 21, gpio.BSRR);
}

static void test_write_pin_16_asserts_and_leaves_bsrr_alone(void) {
    EXPECT_ASSERT(gpio_write(&gpio, 16, true));

    TEST_ASSERT_EQUAL_HEX32(0u, gpio.BSRR);
}


/* ---------------------------------------------------------------- */
/* gpio_set_alternate: argument checks                               */
/* ---------------------------------------------------------------- */

static void test_set_alternate_pin_16_asserts_and_leaves_registers_alone(void) {
    fill_with_ones();

    EXPECT_ASSERT(gpio_set_alternate(&gpio, 16, 5));

    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, gpio.MODER);
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, gpio.AFR[0]);
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, gpio.AFR[1]);
}

static void test_set_alternate_af_16_asserts_and_leaves_registers_alone(void) {
    fill_with_ones();

    EXPECT_ASSERT(gpio_set_alternate(&gpio, 7, 16));

    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, gpio.MODER);
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, gpio.AFR[0]);
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, gpio.AFR[1]);
}


/* ---------------------------------------------------------------- */
/* gpio_set_analog: MODER mode value for "analog" is 0b11            */
/* ---------------------------------------------------------------- */

static void test_set_analog_pin_0_sets_mode_bits_1_0_to_analog(void) {
    gpio_set_analog(&gpio, 0);

    TEST_ASSERT_EQUAL_HEX32(0x00000003u, gpio.MODER);
}

static void test_set_analog_pin_7_sets_mode_bits_15_14_to_analog(void) {
    gpio_set_analog(&gpio, 7);

    TEST_ASSERT_EQUAL_HEX32(0x0000C000u, gpio.MODER);
}

static void test_set_analog_pin_15_sets_mode_bits_31_30_to_analog(void) {
    gpio_set_analog(&gpio, 15);

    TEST_ASSERT_EQUAL_HEX32(0xC0000000u, gpio.MODER);
}

static void test_set_analog_keeps_the_modes_of_the_other_pins(void) {
    gpio.MODER = 0x28000401u;       // pin 0 output, pin 5 output, pin 13 alternate, pin 14 alternate

    gpio_set_analog(&gpio, 4);

    TEST_ASSERT_EQUAL_HEX32(0x28000701u, gpio.MODER);       // pin 4 (9:8) is now 11
}

static void test_set_analog_replaces_the_previous_mode_of_the_same_pin(void) {
    gpio_set_output(&gpio, 5);                                // 01 in bits 11:10
    gpio_set_analog(&gpio, 5);

    TEST_ASSERT_EQUAL_HEX32(0x00000C00u, gpio.MODER);
}

static void test_set_analog_twice_is_the_same_as_once(void) {
    gpio_set_analog(&gpio, 3);
    gpio_set_analog(&gpio, 3);

    TEST_ASSERT_EQUAL_HEX32(0x000000C0u, gpio.MODER);
}

static void test_set_analog_writes_only_moder(void) {
    GPIO_TypeDef untouched = {0};
    gpio_set_analog(&gpio, 9);
    gpio.MODER = 0u;

    TEST_ASSERT_EQUAL_MEMORY(&untouched, &gpio, sizeof gpio);
}

static void test_set_analog_pin_16_asserts_and_leaves_moder_alone(void) {
    EXPECT_ASSERT(gpio_set_analog(&gpio, 16));

    TEST_ASSERT_EQUAL_HEX32(0u, gpio.MODER);
}

/* ---------------------------------------------------------------- */
/* gpio_set_alternate: MODER (2 bits per pin: bits 2*pin+1 : 2*pin)  */
/* mode value for "alternate function" is 0b10                       */
/* ---------------------------------------------------------------- */

static void test_set_alternate_pin_7_sets_mode_bits_15_14_to_alternate(void) {
    fill_with_ones();

    gpio_set_alternate(&gpio, 7, 0);

    TEST_ASSERT_EQUAL_HEX32(0xFFFFBFFFu, gpio.MODER);   // 15:14 = 10, the rest still ones
}

static void test_set_alternate_pin_8_sets_mode_bits_17_16_to_alternate(void) {
    fill_with_ones();

    gpio_set_alternate(&gpio, 8, 0);

    TEST_ASSERT_EQUAL_HEX32(0xFFFEFFFFu, gpio.MODER);   // 17:16 = 10, the rest still ones
}

static void test_set_alternate_pin_15_sets_mode_bits_31_30_to_alternate(void) {
    fill_with_ones();

    gpio_set_alternate(&gpio, 15, 0);

    TEST_ASSERT_EQUAL_HEX32(0xBFFFFFFFu, gpio.MODER);   // 31:30 = 10, the rest still ones
}


/* ---------------------------------------------------------------- */
/* gpio_set_alternate: AFR (4 bits per pin)                          */
/* pins 0..7 live in AFR[0], pins 8..15 in AFR[1]; nibble = pin % 8  */
/* ---------------------------------------------------------------- */

static void test_set_alternate_pin_3_af_9_writes_nibble_3_of_afr0_only(void) {
    fill_with_ones();

    gpio_set_alternate(&gpio, 3, 9);

    TEST_ASSERT_EQUAL_HEX32(0xFFFF9FFFu, gpio.AFR[0]);  // bits 15:12 = 1001
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, gpio.AFR[1]);
}

static void test_set_alternate_pin_7_af_5_writes_top_nibble_of_afr0_only(void) {
    fill_with_ones();                                   // last pin of the low register

    gpio_set_alternate(&gpio, 7, 5);

    TEST_ASSERT_EQUAL_HEX32(0x5FFFFFFFu, gpio.AFR[0]);  // bits 31:28 = 0101
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, gpio.AFR[1]);
}

static void test_set_alternate_pin_8_af_0_clears_bottom_nibble_of_afr1_only(void) {
    fill_with_ones();                                   // first pin of the high register: the MCO1 pin

    gpio_set_alternate(&gpio, 8, 0);

    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, gpio.AFR[0]);
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFF0u, gpio.AFR[1]);  // bits 3:0 = 0000: the old value must be cleared
}

static void test_set_alternate_pin_15_af_3_writes_top_nibble_of_afr1_only(void) {
    fill_with_ones();

    gpio_set_alternate(&gpio, 15, 3);

    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, gpio.AFR[0]);
    TEST_ASSERT_EQUAL_HEX32(0x3FFFFFFFu, gpio.AFR[1]);  // bits 31:28 = 0011
}

static void test_set_alternate_replaces_the_previous_af_of_the_same_pin(void) {
    gpio.AFR[1] = 0x0000000Au;                          // pin 8 currently on AF10

    gpio_set_alternate(&gpio, 8, 5);

    TEST_ASSERT_EQUAL_HEX32(0x00000005u, gpio.AFR[1]);  // 1010 | 0101 would give 1111
}


/* ---------------------------------------------------------------- */
/* gpio_set_speed                                                    */
/* OSPEEDR: 2 bits per pin (bits 2*pin+1 : 2*pin)                    */
/* 0b00 low, 0b01 medium, 0b10 high, 0b11 very high                  */
/* ---------------------------------------------------------------- */

static void test_set_speed_pin_16_asserts_and_leaves_ospeedr_alone(void) {
    gpio.OSPEEDR = 0xFFFFFFFFu;

    EXPECT_ASSERT(gpio_set_speed(&gpio, 16, GPIO_SPEED_VERY_HIGH));

    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, gpio.OSPEEDR);
}

static void test_set_speed_value_4_asserts_and_leaves_ospeedr_alone(void) {
    gpio.OSPEEDR = 0x00000000u;

    EXPECT_ASSERT(gpio_set_speed(&gpio, 8, (GPIO_SPEED)4));   // a cast gets past the compiler: only the ASSERT stops it

    TEST_ASSERT_EQUAL_HEX32(0x00000000u, gpio.OSPEEDR);
}

static void test_set_speed_pin_8_very_high_sets_bits_17_16_only(void) {
    gpio.OSPEEDR = 0x00000000u;                         // the MCO1 pin: every other pin must stay at 0

    gpio_set_speed(&gpio, 8, GPIO_SPEED_VERY_HIGH);

    TEST_ASSERT_EQUAL_HEX32(0x00030000u, gpio.OSPEEDR);
}

static void test_set_speed_pin_8_low_clears_bits_17_16_only(void) {
    gpio.OSPEEDR = 0xFFFFFFFFu;                         // a function that only sets bits (|=) cannot pass this

    gpio_set_speed(&gpio, 8, GPIO_SPEED_LOW);

    TEST_ASSERT_EQUAL_HEX32(0xFFFCFFFFu, gpio.OSPEEDR);
}

static void test_set_speed_pin_7_high_writes_bits_15_14_only(void) {
    gpio.OSPEEDR = 0xFFFFFFFFu;

    gpio_set_speed(&gpio, 7, GPIO_SPEED_HIGH);                // 0b10

    TEST_ASSERT_EQUAL_HEX32(0xFFFFBFFFu, gpio.OSPEEDR);
}

static void test_set_speed_pin_15_medium_writes_bits_31_30_only(void) {
    gpio.OSPEEDR = 0xFFFFFFFFu;                         // last pin: the shift is 30, the largest

    gpio_set_speed(&gpio, 15, GPIO_SPEED_MEDIUM);             // 0b01

    TEST_ASSERT_EQUAL_HEX32(0x7FFFFFFFu, gpio.OSPEEDR);
}

static void test_set_speed_replaces_the_previous_speed_of_the_same_pin(void) {
    gpio.OSPEEDR = 0x00030000u;                         // pin 8 currently very high (0b11)

    gpio_set_speed(&gpio, 8, GPIO_SPEED_MEDIUM);

    TEST_ASSERT_EQUAL_HEX32(0x00010000u, gpio.OSPEEDR); // 0b11 | 0b01 would stay 0b11
}

static void test_set_speed_does_not_touch_moder_or_afr(void) {
    fill_with_ones();

    gpio_set_speed(&gpio, 8, GPIO_SPEED_LOW);

    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, gpio.MODER);
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, gpio.AFR[0]);
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, gpio.AFR[1]);
}


/* ---------------------------------------------------------------- */
/* gpio_set_pull                                                     */
/* PUPDR: 2 bits per pin (bits 2*pin+1 : 2*pin)                      */
/* 0b00 none, 0b01 pull-up, 0b10 pull-down                           */
/* ---------------------------------------------------------------- */

static void test_set_pull_pin_16_asserts_and_leaves_pupdr_alone(void) {
    gpio.PUPDR = 0xFFFFFFFFu;

    EXPECT_ASSERT(gpio_set_pull(&gpio, 16, GPIO_PULL_UP));

    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, gpio.PUPDR);
}

static void test_set_pull_value_3_asserts_and_leaves_pupdr_alone(void) {
    gpio.PUPDR = 0x00000000u;

    EXPECT_ASSERT(gpio_set_pull(&gpio, 9, (GPIO_PULL)3));       // 0b11 is reserved in the hardware

    TEST_ASSERT_EQUAL_HEX32(0x00000000u, gpio.PUPDR);
}

static void test_set_pull_pin_9_up_sets_bits_19_18_to_01_only(void) {
    gpio.PUPDR = 0x00000000u;                           // the I2C1 SDA pin: every other pin stays at 0

    gpio_set_pull(&gpio, 9, GPIO_PULL_UP);

    TEST_ASSERT_EQUAL_HEX32(0x00040000u, gpio.PUPDR);
}

static void test_set_pull_pin_9_down_sets_bits_19_18_to_10_only(void) {
    gpio.PUPDR = 0x00000000u;

    gpio_set_pull(&gpio, 9, GPIO_PULL_DOWN);

    TEST_ASSERT_EQUAL_HEX32(0x00080000u, gpio.PUPDR);
}

static void test_set_pull_pin_9_none_clears_bits_19_18_only(void) {
    gpio.PUPDR = 0xFFFFFFFFu;                           // a function that only sets bits (|=) cannot pass this

    gpio_set_pull(&gpio, 9, GPIO_PULL_NONE);

    TEST_ASSERT_EQUAL_HEX32(0xFFF3FFFFu, gpio.PUPDR);
}

static void test_set_pull_pin_0_up_writes_bits_1_0(void) {
    gpio.PUPDR = 0x00000000u;

    gpio_set_pull(&gpio, 0, GPIO_PULL_UP);

    TEST_ASSERT_EQUAL_HEX32(0x00000001u, gpio.PUPDR);
}

static void test_set_pull_pin_15_up_writes_bits_31_30(void) {
    gpio.PUPDR = 0x00000000u;                           // last pin: the shift is 30, the largest

    gpio_set_pull(&gpio, 15, GPIO_PULL_UP);

    TEST_ASSERT_EQUAL_HEX32(0x40000000u, gpio.PUPDR);
}

static void test_set_pull_pin_15_down_writes_bits_31_30(void) {
    gpio.PUPDR = 0x00000000u;

    gpio_set_pull(&gpio, 15, GPIO_PULL_DOWN);

    TEST_ASSERT_EQUAL_HEX32(0x80000000u, gpio.PUPDR);
}

static void test_set_pull_replaces_the_previous_pull_of_the_same_pin(void) {
    gpio.PUPDR = 0x00080000u;                           // pin 9 currently pull-down (0b10)

    gpio_set_pull(&gpio, 9, GPIO_PULL_UP);

    TEST_ASSERT_EQUAL_HEX32(0x00040000u, gpio.PUPDR);   // 0b10 | 0b01 would give 0b11
}

static void test_set_pull_keeps_the_neighbour_pin_when_both_i2c_pins_are_set(void) {
    gpio.PUPDR = 0x00000000u;

    gpio_set_pull(&gpio, 8, GPIO_PULL_UP);              // SCL
    gpio_set_pull(&gpio, 9, GPIO_PULL_UP);              // SDA

    TEST_ASSERT_EQUAL_HEX32(0x00050000u, gpio.PUPDR);
}

static void test_set_pull_does_not_touch_the_other_registers(void) {
    gpio.MODER = gpio.OTYPER = gpio.OSPEEDR = 0xFFFFFFFFu;
    gpio.AFR[0] = gpio.AFR[1] = 0xFFFFFFFFu;

    gpio_set_pull(&gpio, 9, GPIO_PULL_UP);

    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, gpio.MODER);
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, gpio.OTYPER);
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, gpio.OSPEEDR);
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, gpio.AFR[0]);
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, gpio.AFR[1]);
}

/* ---------------------------------------------------------------- */
/* gpio_set_output_type                                              */
/* OTYPER: 1 bit per pin (bit pin): 0 push-pull, 1 open-drain        */
/* ---------------------------------------------------------------- */

static void test_set_output_type_pin_16_asserts_and_leaves_otyper_alone(void) {
    gpio.OTYPER = 0xFFFFFFFFu;

    EXPECT_ASSERT(gpio_set_output_type(&gpio, 16, GPIO_OTYPE_OPEN_DRAIN));

    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, gpio.OTYPER);
}

static void test_set_output_type_value_2_asserts_and_leaves_otyper_alone(void) {
    gpio.OTYPER = 0x00000000u;

    EXPECT_ASSERT(gpio_set_output_type(&gpio, 9, (GPIO_OTYPE)2));

    TEST_ASSERT_EQUAL_HEX32(0x00000000u, gpio.OTYPER);
}

static void test_set_output_type_pin_9_open_drain_sets_bit_9_only(void) {
    gpio.OTYPER = 0x00000000u;

    gpio_set_output_type(&gpio, 9, GPIO_OTYPE_OPEN_DRAIN);

    TEST_ASSERT_EQUAL_HEX32(0x00000200u, gpio.OTYPER);
}

static void test_set_output_type_pin_9_push_pull_clears_bit_9_only(void) {
    gpio.OTYPER = 0xFFFFFFFFu;                          // a function that only sets bits (|=) cannot pass this

    gpio_set_output_type(&gpio, 9, GPIO_OTYPE_PUSH_PULL);

    TEST_ASSERT_EQUAL_HEX32(0xFFFFFDFFu, gpio.OTYPER);
}

static void test_set_output_type_push_pull_on_a_clear_bit_changes_nothing(void) {
    gpio.OTYPER = 0x00000000u;

    gpio_set_output_type(&gpio, 9, GPIO_OTYPE_PUSH_PULL);

    TEST_ASSERT_EQUAL_HEX32(0x00000000u, gpio.OTYPER);
}

static void test_set_output_type_pin_0_open_drain_sets_bit_0(void) {
    gpio.OTYPER = 0x00000000u;

    gpio_set_output_type(&gpio, 0, GPIO_OTYPE_OPEN_DRAIN);

    TEST_ASSERT_EQUAL_HEX32(0x00000001u, gpio.OTYPER);
}

static void test_set_output_type_pin_15_open_drain_sets_bit_15(void) {
    gpio.OTYPER = 0x00000000u;

    gpio_set_output_type(&gpio, 15, GPIO_OTYPE_OPEN_DRAIN);

    TEST_ASSERT_EQUAL_HEX32(0x00008000u, gpio.OTYPER);
}

static void test_set_output_type_keeps_the_other_pins(void) {
    gpio.OTYPER = 0x00000101u;                          // pins 0 and 8 already open-drain

    gpio_set_output_type(&gpio, 9, GPIO_OTYPE_OPEN_DRAIN);

    TEST_ASSERT_EQUAL_HEX32(0x00000301u, gpio.OTYPER);
}

static void test_set_output_type_does_not_touch_the_other_registers(void) {
    gpio.MODER = gpio.PUPDR = gpio.OSPEEDR = 0xFFFFFFFFu;
    gpio.AFR[0] = gpio.AFR[1] = 0xFFFFFFFFu;

    gpio_set_output_type(&gpio, 9, GPIO_OTYPE_OPEN_DRAIN);

    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, gpio.MODER);
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, gpio.PUPDR);
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, gpio.OSPEEDR);
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, gpio.AFR[0]);
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, gpio.AFR[1]);
}

/* ---------------------------------------------------------------- */
/* the I2C1 pin setup, all three helpers together                    */
/* ---------------------------------------------------------------- */

static void test_i2c_pins_pb8_pb9_open_drain_pull_up_af4(void) {
    for (uint32_t pin = 8; pin <= 9; pin++) {
        gpio_set_alternate(&gpio, pin, 4);
        gpio_set_output_type(&gpio, pin, GPIO_OTYPE_OPEN_DRAIN);
        gpio_set_pull(&gpio, pin, GPIO_PULL_UP);
    }

    TEST_ASSERT_EQUAL_HEX32(0x000A0000u, gpio.MODER);   // pins 8, 9: alternate (0b10)
    TEST_ASSERT_EQUAL_HEX32(0x00000044u, gpio.AFR[1]);  // nibbles 0 and 1: AF4
    TEST_ASSERT_EQUAL_HEX32(0x00000300u, gpio.OTYPER);  // bits 8, 9: open-drain
    TEST_ASSERT_EQUAL_HEX32(0x00050000u, gpio.PUPDR);   // pins 8, 9: pull-up (0b01)
}


/* ---------------------------------------------------------------- */
/* gpio_is_set_high / gpio_is_set_low  (read the input register)      */
/*                                                                    */
/* The Nucleo user button on PC13 is active low: pressed = pin low.   */
/* ---------------------------------------------------------------- */

void test_is_set_high_pin_13_set_in_idr_is_true(void) {
    gpio.IDR = 0x00002000u;
    TEST_ASSERT_TRUE(gpio_is_set_high(&gpio, 13u));
}

void test_is_set_high_pin_13_clear_in_idr_is_false(void) {
    gpio.IDR = 0xFFFFDFFFu;         // every pin high except 13
    TEST_ASSERT_FALSE(gpio_is_set_high(&gpio, 13u));
}

void test_is_set_low_pin_13_clear_in_idr_is_true(void) {
    gpio.IDR = 0xFFFFDFFFu;         // button pressed, everything else high
    TEST_ASSERT_TRUE(gpio_is_set_low(&gpio, 13u));
}

void test_is_set_low_pin_13_set_in_idr_is_false(void) {
    gpio.IDR = 0x00002000u;         // button released
    TEST_ASSERT_FALSE(gpio_is_set_low(&gpio, 13u));
}

void test_is_set_high_and_low_are_opposites_for_every_pin(void) {
    for (uint32_t pin = 0u; pin < 16u; pin++) {
        gpio.IDR = 1u << pin;
        TEST_ASSERT_TRUE(gpio_is_set_high(&gpio, pin));
        TEST_ASSERT_FALSE(gpio_is_set_low(&gpio, pin));
        gpio.IDR = ~(1u << pin) & 0xFFFFu;
        TEST_ASSERT_FALSE(gpio_is_set_high(&gpio, pin));
        TEST_ASSERT_TRUE(gpio_is_set_low(&gpio, pin));
    }
}

void test_is_set_ignores_the_neighbour_pins(void) {
    gpio.IDR = 0x00005000u;         // pins 12 and 14 high, 13 low
    TEST_ASSERT_TRUE(gpio_is_set_low(&gpio, 13u));
    TEST_ASSERT_FALSE(gpio_is_set_high(&gpio, 13u));
}

void test_is_set_does_not_modify_any_register(void) {
    gpio.IDR = 0x00002000u;
    gpio.MODER = 0x12345678u;
    (void)gpio_is_set_high(&gpio, 13u);
    (void)gpio_is_set_low(&gpio, 13u);
    TEST_ASSERT_EQUAL_HEX32(0x00002000u, gpio.IDR);
    TEST_ASSERT_EQUAL_HEX32(0x12345678u, gpio.MODER);
}

void test_is_set_high_pin_16_asserts(void) {
    EXPECT_ASSERT((void)gpio_is_set_high(&gpio, 16u));
}

void test_is_set_low_pin_16_asserts(void) {
    EXPECT_ASSERT((void)gpio_is_set_low(&gpio, 16u));
}


int main(void) {
    UNITY_BEGIN();

    RUN_TEST(test_set_output_pin_5_sets_only_that_pins_mode_to_output);
    RUN_TEST(test_set_output_pin_16_asserts_and_leaves_moder_alone);

    RUN_TEST(test_write_on_writes_the_set_half_of_bsrr);
    RUN_TEST(test_write_off_writes_the_reset_half_of_bsrr);
    RUN_TEST(test_write_pin_16_asserts_and_leaves_bsrr_alone);

    RUN_TEST(test_set_analog_pin_0_sets_mode_bits_1_0_to_analog);
    RUN_TEST(test_set_analog_pin_7_sets_mode_bits_15_14_to_analog);
    RUN_TEST(test_set_analog_pin_15_sets_mode_bits_31_30_to_analog);
    RUN_TEST(test_set_analog_keeps_the_modes_of_the_other_pins);
    RUN_TEST(test_set_analog_replaces_the_previous_mode_of_the_same_pin);
    RUN_TEST(test_set_analog_twice_is_the_same_as_once);
    RUN_TEST(test_set_analog_writes_only_moder);
    RUN_TEST(test_set_analog_pin_16_asserts_and_leaves_moder_alone);
    RUN_TEST(test_set_alternate_pin_16_asserts_and_leaves_registers_alone);
    RUN_TEST(test_set_alternate_af_16_asserts_and_leaves_registers_alone);

    RUN_TEST(test_set_alternate_pin_7_sets_mode_bits_15_14_to_alternate);
    RUN_TEST(test_set_alternate_pin_8_sets_mode_bits_17_16_to_alternate);
    RUN_TEST(test_set_alternate_pin_15_sets_mode_bits_31_30_to_alternate);

    RUN_TEST(test_set_alternate_pin_3_af_9_writes_nibble_3_of_afr0_only);
    RUN_TEST(test_set_alternate_pin_7_af_5_writes_top_nibble_of_afr0_only);
    RUN_TEST(test_set_alternate_pin_8_af_0_clears_bottom_nibble_of_afr1_only);
    RUN_TEST(test_set_alternate_pin_15_af_3_writes_top_nibble_of_afr1_only);
    RUN_TEST(test_set_alternate_replaces_the_previous_af_of_the_same_pin);

    RUN_TEST(test_set_speed_pin_16_asserts_and_leaves_ospeedr_alone);
    RUN_TEST(test_set_speed_value_4_asserts_and_leaves_ospeedr_alone);
    RUN_TEST(test_set_speed_pin_8_very_high_sets_bits_17_16_only);
    RUN_TEST(test_set_speed_pin_8_low_clears_bits_17_16_only);
    RUN_TEST(test_set_speed_pin_7_high_writes_bits_15_14_only);
    RUN_TEST(test_set_speed_pin_15_medium_writes_bits_31_30_only);
    RUN_TEST(test_set_speed_replaces_the_previous_speed_of_the_same_pin);
    RUN_TEST(test_set_speed_does_not_touch_moder_or_afr);

    RUN_TEST(test_set_pull_pin_16_asserts_and_leaves_pupdr_alone);
    RUN_TEST(test_set_pull_value_3_asserts_and_leaves_pupdr_alone);
    RUN_TEST(test_set_pull_pin_9_up_sets_bits_19_18_to_01_only);
    RUN_TEST(test_set_pull_pin_9_down_sets_bits_19_18_to_10_only);
    RUN_TEST(test_set_pull_pin_9_none_clears_bits_19_18_only);
    RUN_TEST(test_set_pull_pin_0_up_writes_bits_1_0);
    RUN_TEST(test_set_pull_pin_15_up_writes_bits_31_30);
    RUN_TEST(test_set_pull_pin_15_down_writes_bits_31_30);
    RUN_TEST(test_set_pull_replaces_the_previous_pull_of_the_same_pin);
    RUN_TEST(test_set_pull_keeps_the_neighbour_pin_when_both_i2c_pins_are_set);
    RUN_TEST(test_set_pull_does_not_touch_the_other_registers);

    RUN_TEST(test_set_output_type_pin_16_asserts_and_leaves_otyper_alone);
    RUN_TEST(test_set_output_type_value_2_asserts_and_leaves_otyper_alone);
    RUN_TEST(test_set_output_type_pin_9_open_drain_sets_bit_9_only);
    RUN_TEST(test_set_output_type_pin_9_push_pull_clears_bit_9_only);
    RUN_TEST(test_set_output_type_push_pull_on_a_clear_bit_changes_nothing);
    RUN_TEST(test_set_output_type_pin_0_open_drain_sets_bit_0);
    RUN_TEST(test_set_output_type_pin_15_open_drain_sets_bit_15);
    RUN_TEST(test_set_output_type_keeps_the_other_pins);
    RUN_TEST(test_set_output_type_does_not_touch_the_other_registers);

    RUN_TEST(test_i2c_pins_pb8_pb9_open_drain_pull_up_af4);

    RUN_TEST(test_is_set_high_pin_13_set_in_idr_is_true);
    RUN_TEST(test_is_set_high_pin_13_clear_in_idr_is_false);
    RUN_TEST(test_is_set_low_pin_13_clear_in_idr_is_true);
    RUN_TEST(test_is_set_low_pin_13_set_in_idr_is_false);
    RUN_TEST(test_is_set_high_and_low_are_opposites_for_every_pin);
    RUN_TEST(test_is_set_ignores_the_neighbour_pins);
    RUN_TEST(test_is_set_does_not_modify_any_register);
    RUN_TEST(test_is_set_high_pin_16_asserts);
    RUN_TEST(test_is_set_low_pin_16_asserts);

    return UNITY_END();
}
