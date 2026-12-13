#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "unity.h"
#include "common.h"
#include "image.h"

// The contract, written out as plain numbers so a wrong constant in the header is caught.
//   image layout:  [0] initial sp, [4] reset vector, ... header at 0x200 (32 bytes) ...
//   header:        +0 magic, +4 version, +8 image_size, +12 crc32, +16 app_version, +20..31 reserved
//   crc32 covers   bytes [0, image_size) except the 4 bytes of the crc field
#define HDR 0x200u
#define OFF_MAGIC (HDR + 0u)
#define OFF_VER (HDR + 4u)
#define OFF_SIZE (HDR + 8u)
#define OFF_CRC (HDR + 12u)
#define OFF_APPVER (HDR + 16u)
#define HDR_END (HDR + 32u)

#define APP_BASE 0x08010000u
#define RAM_START 0x20000000u
#define RAM_END 0x20020000u

#define IMG_SIZE 0x400u   // size the image declares
#define BUF_SIZE 0x800u   // buffer / flash region: bigger than the image

static uint8_t img[BUF_SIZE];

static void put32(uint8_t *b, size_t off, uint32_t v) {
    b[off + 0u] = (uint8_t)(v);
    b[off + 1u] = (uint8_t)(v >> 8);
    b[off + 2u] = (uint8_t)(v >> 16);
    b[off + 3u] = (uint8_t)(v >> 24);
}

// the host script's rule: crc of the whole image with the crc field read as zeros
static uint32_t image_crc(const uint8_t *b, uint32_t size) {
    const uint8_t zeros[4] = {0, 0, 0, 0};

    uint32_t crc = common_crc32(b, OFF_CRC);
    crc = common_crc32_update(crc, zeros, sizeof zeros);
    return common_crc32_update(crc, b + OFF_CRC + 4u, size - (OFF_CRC + 4u));
}

// recompute and store the crc, so a test can break exactly one other rule
static void finalize(uint8_t *b) {
    uint32_t size = (uint32_t)b[OFF_SIZE] | ((uint32_t)b[OFF_SIZE + 1u] << 8) |
                    ((uint32_t)b[OFF_SIZE + 2u] << 16) | ((uint32_t)b[OFF_SIZE + 3u] << 24);

    if (size >= HDR_END && size <= BUF_SIZE) {
        put32(b, OFF_CRC, image_crc(b, size));
    }
}

static void build_valid(uint8_t *b) {
    memset(b, 0xFF, BUF_SIZE);

    for (size_t i = 0x20u; i < IMG_SIZE; i++) {   // some "code" after the vectors
        b[i] = (uint8_t)(i * 7u);
    }

    put32(b, 0u, RAM_END);                  // initial stack pointer
    put32(b, 4u, APP_BASE + HDR_END + 1u);  // reset vector: right after the header, Thumb bit set

    put32(b, OFF_MAGIC, 0xB007AB1Eu);
    put32(b, OFF_VER, 1u);
    put32(b, OFF_SIZE, IMG_SIZE);
    put32(b, OFF_APPVER, 3u);
    put32(b, HDR + 20u, 0xFFFFFFFFu);
    put32(b, HDR + 24u, 0xFFFFFFFFu);
    put32(b, HDR + 28u, 0xFFFFFFFFu);

    finalize(b);
}

void setUp(void) {
    build_valid(img);
}

void tearDown(void) {}

// ---- the happy path ----

static void test_valid_image_is_accepted(void) {
    TEST_ASSERT_EQUAL(IMAGE_OK, image_validate(img, BUF_SIZE));
}

static void test_valid_when_flash_region_is_exactly_the_image(void) {
    TEST_ASSERT_EQUAL(IMAGE_OK, image_validate(img, IMG_SIZE));
}

static void test_validation_does_not_modify_the_image(void) {
    uint8_t copy[BUF_SIZE];
    memcpy(copy, img, sizeof copy);

    (void)image_validate(img, BUF_SIZE);

    TEST_ASSERT_EQUAL_MEMORY(copy, img, sizeof copy);
}

static void test_image_at_an_odd_address_is_accepted(void) {
    // flash reads are byte-wise: no unaligned word access (UBSan would flag a cast)
    static uint8_t shifted[BUF_SIZE + 1u];
    memcpy(&shifted[1], img, BUF_SIZE);

    TEST_ASSERT_EQUAL(IMAGE_OK, image_validate(&shifted[1], BUF_SIZE));
}

static void test_bytes_after_image_size_are_not_covered(void) {
    img[IMG_SIZE] ^= 0xFFu;
    img[BUF_SIZE - 1u] ^= 0x55u;

    TEST_ASSERT_EQUAL(IMAGE_OK, image_validate(img, BUF_SIZE));
}

static void test_app_version_can_be_anything(void) {
    put32(img, OFF_APPVER, 0xFFFFFFFFu);
    finalize(img);
    TEST_ASSERT_EQUAL(IMAGE_OK, image_validate(img, BUF_SIZE));

    put32(img, OFF_APPVER, 0u);
    finalize(img);
    TEST_ASSERT_EQUAL(IMAGE_OK, image_validate(img, BUF_SIZE));
}

// ---- NULL and flash regions too small to even hold a header ----

static void test_null_base(void) {
    TEST_ASSERT_EQUAL(IMAGE_ERR_NULL, image_validate(nullptr, BUF_SIZE));
    TEST_ASSERT_EQUAL(IMAGE_ERR_NULL, image_validate(nullptr, 0u));
}

static void test_region_too_small_for_the_header_is_rejected_without_reading_it(void) {
    // an exact-size heap block: reading at offset 0x200 would be caught by AddressSanitizer
    for (size_t size = 0u; size < HDR_END; size += 0x40u) {
        uint8_t *tiny = malloc(size == 0u ? 1u : size);
        TEST_ASSERT_NOT_NULL(tiny);
        memset(tiny, 0xAB, size == 0u ? 1u : size);

        TEST_ASSERT_EQUAL(IMAGE_ERR_SIZE, image_validate(tiny, size));

        free(tiny);
    }
}

static void test_region_one_byte_short_of_the_header_end(void) {
    TEST_ASSERT_EQUAL(IMAGE_ERR_SIZE, image_validate(img, HDR_END - 1u));
}

static void test_never_reads_past_max_size(void) {
    uint8_t *exact = malloc(IMG_SIZE);
    TEST_ASSERT_NOT_NULL(exact);
    memcpy(exact, img, IMG_SIZE);

    TEST_ASSERT_EQUAL(IMAGE_OK, image_validate(exact, IMG_SIZE));

    free(exact);
}

// ---- magic and version ----

static void test_erased_flash_is_rejected_as_no_magic(void) {
    memset(img, 0xFF, BUF_SIZE);

    TEST_ASSERT_EQUAL(IMAGE_ERR_MAGIC, image_validate(img, BUF_SIZE));
}

static void test_all_zero_flash_is_rejected_as_no_magic(void) {
    memset(img, 0x00, BUF_SIZE);

    TEST_ASSERT_EQUAL(IMAGE_ERR_MAGIC, image_validate(img, BUF_SIZE));
}

static void test_wrong_magic(void) {
    put32(img, OFF_MAGIC, 0xB007AB1Fu);
    finalize(img);
    TEST_ASSERT_EQUAL(IMAGE_ERR_MAGIC, image_validate(img, BUF_SIZE));

    put32(img, OFF_MAGIC, 0x1EAB07B0u);  // byte-swapped
    finalize(img);
    TEST_ASSERT_EQUAL(IMAGE_ERR_MAGIC, image_validate(img, BUF_SIZE));
}

static void test_version_zero_and_future_versions_are_rejected(void) {
    const uint32_t bad[] = {0u, 2u, 0x100u, 0xFFFFFFFFu};

    for (size_t i = 0u; i < sizeof bad / sizeof bad[0]; i++) {
        build_valid(img);
        put32(img, OFF_VER, bad[i]);
        finalize(img);

        TEST_ASSERT_EQUAL(IMAGE_ERR_VERSION, image_validate(img, BUF_SIZE));
    }
}

// ---- image_size ----

static void test_image_size_too_small_for_the_header(void) {
    const uint32_t bad[] = {0u, 4u, HDR, HDR_END - 4u};

    for (size_t i = 0u; i < sizeof bad / sizeof bad[0]; i++) {
        build_valid(img);
        put32(img, OFF_SIZE, bad[i]);
        finalize(img);

        TEST_ASSERT_EQUAL(IMAGE_ERR_SIZE, image_validate(img, BUF_SIZE));
    }
}

static void test_image_size_exactly_the_header_end_is_the_smallest_accepted_size(void) {
    // an image that is only vectors + header has no code: the entry rule rejects it, not the size rule
    put32(img, OFF_SIZE, HDR_END);
    finalize(img);

    TEST_ASSERT_NOT_EQUAL(IMAGE_ERR_SIZE, image_validate(img, BUF_SIZE));
}

static void test_image_size_not_a_multiple_of_four(void) {
    const uint32_t bad[] = {IMG_SIZE - 1u, IMG_SIZE - 2u, IMG_SIZE - 3u, IMG_SIZE + 1u};

    for (size_t i = 0u; i < sizeof bad / sizeof bad[0]; i++) {
        build_valid(img);
        put32(img, OFF_SIZE, bad[i]);
        finalize(img);

        TEST_ASSERT_EQUAL(IMAGE_ERR_SIZE, image_validate(img, BUF_SIZE));
    }
}

static void test_image_size_larger_than_the_flash_region(void) {
    TEST_ASSERT_EQUAL(IMAGE_ERR_SIZE, image_validate(img, IMG_SIZE - 4u));

    put32(img, OFF_SIZE, BUF_SIZE + 4u);
    TEST_ASSERT_EQUAL(IMAGE_ERR_SIZE, image_validate(img, BUF_SIZE));

    put32(img, OFF_SIZE, 0xFFFFFFFCu);
    TEST_ASSERT_EQUAL(IMAGE_ERR_SIZE, image_validate(img, BUF_SIZE));

    put32(img, OFF_SIZE, 0xFFFFFFFFu);
    TEST_ASSERT_EQUAL(IMAGE_ERR_SIZE, image_validate(img, BUF_SIZE));
}

static void test_image_size_equal_to_the_region_is_accepted(void) {
    put32(img, OFF_SIZE, BUF_SIZE);
    finalize(img);

    TEST_ASSERT_EQUAL(IMAGE_OK, image_validate(img, BUF_SIZE));
}

// ---- initial stack pointer: inside (RAM_START, RAM_END], 8-byte aligned ----

static void check_stack(uint32_t sp, IMAGE_STATUS expected) {
    build_valid(img);
    put32(img, 0u, sp);
    finalize(img);

    TEST_ASSERT_EQUAL_MESSAGE(expected, image_validate(img, BUF_SIZE), "stack pointer value");
}

static void test_stack_pointer_at_the_top_of_ram_is_accepted(void) {
    check_stack(RAM_END, IMAGE_OK);
    check_stack(RAM_END - 8u, IMAGE_OK);
    check_stack(RAM_START + 8u, IMAGE_OK);
    check_stack(RAM_START + 0x1000u, IMAGE_OK);
}

static void test_stack_pointer_outside_ram_is_rejected(void) {
    check_stack(0u, IMAGE_ERR_STACK);
    check_stack(0xFFFFFFFFu, IMAGE_ERR_STACK);          // erased word
    check_stack(APP_BASE, IMAGE_ERR_STACK);             // points into flash
    check_stack(RAM_START - 8u, IMAGE_ERR_STACK);
    check_stack(RAM_START, IMAGE_ERR_STACK);            // nothing below it to push into
    check_stack(RAM_END + 8u, IMAGE_ERR_STACK);
    check_stack(0x20020001u, IMAGE_ERR_STACK);
    check_stack(0x2001FFFFu, IMAGE_ERR_STACK);
    check_stack(0x40000000u, IMAGE_ERR_STACK);          // peripheral space
}

static void test_stack_pointer_must_be_8_byte_aligned(void) {
    check_stack(RAM_END - 4u, IMAGE_ERR_STACK);
    check_stack(RAM_END - 1u, IMAGE_ERR_STACK);
    check_stack(RAM_END - 2u, IMAGE_ERR_STACK);
    check_stack(RAM_START + 0x1004u, IMAGE_ERR_STACK);
}

// ---- reset vector: Thumb bit set, address in [APP_BASE + HDR_END, APP_BASE + image_size) ----

static void check_entry(uint32_t entry, IMAGE_STATUS expected) {
    build_valid(img);
    put32(img, 4u, entry);
    finalize(img);

    TEST_ASSERT_EQUAL_MESSAGE(expected, image_validate(img, BUF_SIZE), "reset vector value");
}

static void test_entry_inside_the_code_is_accepted(void) {
    check_entry(APP_BASE + HDR_END + 1u, IMAGE_OK);        // first byte of code
    check_entry(APP_BASE + 0x300u + 1u, IMAGE_OK);
    check_entry(APP_BASE + IMG_SIZE - 2u + 1u, IMAGE_OK);  // last halfword of the image
}

static void test_entry_without_the_thumb_bit_is_rejected(void) {
    check_entry(APP_BASE + HDR_END, IMAGE_ERR_ENTRY);
    check_entry(APP_BASE + 0x300u, IMAGE_ERR_ENTRY);
}

static void test_entry_outside_the_image_is_rejected(void) {
    check_entry(0u, IMAGE_ERR_ENTRY);
    check_entry(1u, IMAGE_ERR_ENTRY);
    check_entry(0xFFFFFFFFu, IMAGE_ERR_ENTRY);                  // erased word, odd
    check_entry(APP_BASE - 1u, IMAGE_ERR_ENTRY);                // just below the app
    check_entry(0x08000001u, IMAGE_ERR_ENTRY);                  // inside the bootloader
    check_entry(APP_BASE + IMG_SIZE + 1u, IMAGE_ERR_ENTRY);     // first address past the image
    check_entry(APP_BASE + IMG_SIZE + 0x100u + 1u, IMAGE_ERR_ENTRY);
    check_entry(RAM_START + 1u, IMAGE_ERR_ENTRY);               // RAM, not flash
}

static void test_entry_inside_the_vectors_or_header_is_rejected(void) {
    check_entry(APP_BASE + 1u, IMAGE_ERR_ENTRY);               // the vector table itself
    check_entry(APP_BASE + HDR + 1u, IMAGE_ERR_ENTRY);         // the header
    check_entry(APP_BASE + HDR_END - 2u + 1u, IMAGE_ERR_ENTRY);
}

// ---- crc ----

static void test_any_flipped_bit_in_the_covered_range_is_detected(void) {
    const size_t positions[] = {0u, 3u, 4u, 0x20u, OFF_MAGIC, OFF_VER, OFF_SIZE, OFF_APPVER,
                                HDR + 20u, HDR_END, 0x300u, IMG_SIZE - 1u};

    for (size_t i = 0u; i < sizeof positions / sizeof positions[0]; i++) {
        build_valid(img);
        img[positions[i]] ^= 0x01u;

        const IMAGE_STATUS s = image_validate(img, BUF_SIZE);

        // flipping a bit of the magic/version/size/vectors trips an earlier rule, which is fine:
        // the point is that the image is never accepted
        TEST_ASSERT_NOT_EQUAL_MESSAGE(IMAGE_OK, s, "a damaged image was accepted");
    }
}

static void test_damage_in_the_code_reports_a_crc_error(void) {
    img[0x300u] ^= 0x10u;
    TEST_ASSERT_EQUAL(IMAGE_ERR_CRC, image_validate(img, BUF_SIZE));

    build_valid(img);
    img[IMG_SIZE - 1u] ^= 0x80u;  // the very last covered byte
    TEST_ASSERT_EQUAL(IMAGE_ERR_CRC, image_validate(img, BUF_SIZE));

    build_valid(img);
    img[HDR_END] ^= 0x01u;        // the first byte after the header
    TEST_ASSERT_EQUAL(IMAGE_ERR_CRC, image_validate(img, BUF_SIZE));
}

static void test_damage_in_the_gap_or_header_fields_is_a_crc_error(void) {
    img[0x100u] ^= 0x01u;         // the 0xFF gap between vectors and header
    TEST_ASSERT_EQUAL(IMAGE_ERR_CRC, image_validate(img, BUF_SIZE));

    build_valid(img);
    img[OFF_APPVER] ^= 0x01u;
    TEST_ASSERT_EQUAL(IMAGE_ERR_CRC, image_validate(img, BUF_SIZE));

    build_valid(img);
    img[HDR + 20u] ^= 0x01u;      // reserved
    TEST_ASSERT_EQUAL(IMAGE_ERR_CRC, image_validate(img, BUF_SIZE));
}

static void test_wrong_stored_crc(void) {
    img[OFF_CRC] ^= 0x01u;
    TEST_ASSERT_EQUAL(IMAGE_ERR_CRC, image_validate(img, BUF_SIZE));

    build_valid(img);
    put32(img, OFF_CRC, 0u);
    TEST_ASSERT_EQUAL(IMAGE_ERR_CRC, image_validate(img, BUF_SIZE));

    build_valid(img);
    put32(img, OFF_CRC, 0xFFFFFFFFu);   // the placeholder before the host script runs
    TEST_ASSERT_EQUAL(IMAGE_ERR_CRC, image_validate(img, BUF_SIZE));
}

static void test_the_crc_field_itself_is_not_part_of_what_is_summed(void) {
    // the stored value is replaced by zeros while summing: any crc that matches is accepted
    // only when it equals the sum, and the sum does not depend on what the field held before
    build_valid(img);
    const uint32_t good = image_crc(img, IMG_SIZE);

    put32(img, OFF_CRC, 0x12345678u);
    TEST_ASSERT_EQUAL(IMAGE_ERR_CRC, image_validate(img, BUF_SIZE));

    put32(img, OFF_CRC, good);
    TEST_ASSERT_EQUAL(IMAGE_OK, image_validate(img, BUF_SIZE));
}

// ---- when two rules are broken at once, the earlier one in the list is reported ----

static void test_precedence_magic_before_everything(void) {
    put32(img, OFF_MAGIC, 0u);
    put32(img, OFF_VER, 9u);
    put32(img, OFF_SIZE, 3u);
    put32(img, 0u, 0u);
    put32(img, 4u, 0u);

    TEST_ASSERT_EQUAL(IMAGE_ERR_MAGIC, image_validate(img, BUF_SIZE));
}

static void test_precedence_version_before_size(void) {
    put32(img, OFF_VER, 9u);
    put32(img, OFF_SIZE, 3u);

    TEST_ASSERT_EQUAL(IMAGE_ERR_VERSION, image_validate(img, BUF_SIZE));
}

static void test_precedence_size_before_stack(void) {
    put32(img, OFF_SIZE, 3u);
    put32(img, 0u, 0u);

    TEST_ASSERT_EQUAL(IMAGE_ERR_SIZE, image_validate(img, BUF_SIZE));
}

static void test_precedence_stack_before_entry(void) {
    put32(img, 0u, 0u);
    put32(img, 4u, 0u);

    TEST_ASSERT_EQUAL(IMAGE_ERR_STACK, image_validate(img, BUF_SIZE));
}

static void test_precedence_entry_before_crc(void) {
    put32(img, 4u, 0u);   // crc is now also stale

    TEST_ASSERT_EQUAL(IMAGE_ERR_ENTRY, image_validate(img, BUF_SIZE));
}

// ---- image_get_entry: validates, then hands back the stack pointer and reset vector ----

#define SENTINEL 0xA5A5A5A5u

static Image_Entry sentinel_entry(void) {
    return (Image_Entry){.sp = {.value = SENTINEL}, .rv = {.value = SENTINEL}};
}

static void assert_entry_untouched(const Image_Entry *entry) {
    TEST_ASSERT_EQUAL_HEX32(SENTINEL, entry->sp.value);
    TEST_ASSERT_EQUAL_HEX32(SENTINEL, entry->rv.value);
}

static void test_entry_of_a_valid_image(void) {
    Image_Entry entry = sentinel_entry();

    TEST_ASSERT_EQUAL(IMAGE_OK, image_get_entry(img, BUF_SIZE, &entry));
    TEST_ASSERT_EQUAL_HEX32(RAM_END, entry.sp.value);
    TEST_ASSERT_EQUAL_HEX32(APP_BASE + HDR_END + 1u, entry.rv.value);
}

static void test_entry_returns_word_0_and_word_1_not_other_words(void) {
    put32(img, 0u, RAM_START + 0x1F000u);
    put32(img, 4u, APP_BASE + 0x300u + 1u);
    put32(img, 8u, 0x11111111u);    // neighbours must not leak into the result
    put32(img, 12u, 0x22222222u);
    finalize(img);

    Image_Entry entry = sentinel_entry();

    TEST_ASSERT_EQUAL(IMAGE_OK, image_get_entry(img, BUF_SIZE, &entry));
    TEST_ASSERT_EQUAL_HEX32(RAM_START + 0x1F000u, entry.sp.value);
    TEST_ASSERT_EQUAL_HEX32(APP_BASE + 0x300u + 1u, entry.rv.value);
}

static void test_entry_keeps_the_thumb_bit(void) {
    Image_Entry entry = sentinel_entry();

    TEST_ASSERT_EQUAL(IMAGE_OK, image_get_entry(img, BUF_SIZE, &entry));
    TEST_ASSERT_EQUAL_HEX32(1u, entry.rv.value & 1u);   // bx needs the bit as stored
}

static void test_entry_does_not_modify_the_image(void) {
    uint8_t copy[BUF_SIZE];
    memcpy(copy, img, sizeof copy);
    Image_Entry entry = sentinel_entry();

    (void)image_get_entry(img, BUF_SIZE, &entry);

    TEST_ASSERT_EQUAL_MEMORY(copy, img, sizeof copy);
}

static void test_entry_from_an_image_at_an_odd_address(void) {
    static uint8_t shifted[BUF_SIZE + 1u];
    memcpy(&shifted[1], img, BUF_SIZE);
    Image_Entry entry = sentinel_entry();

    TEST_ASSERT_EQUAL(IMAGE_OK, image_get_entry(&shifted[1], BUF_SIZE, &entry));
    TEST_ASSERT_EQUAL_HEX32(RAM_END, entry.sp.value);
}

static void test_entry_null_arguments(void) {
    Image_Entry entry = sentinel_entry();

    TEST_ASSERT_EQUAL(IMAGE_ERR_NULL, image_get_entry(nullptr, BUF_SIZE, &entry));
    assert_entry_untouched(&entry);

    TEST_ASSERT_EQUAL(IMAGE_ERR_NULL, image_get_entry(img, BUF_SIZE, nullptr));
    TEST_ASSERT_EQUAL(IMAGE_ERR_NULL, image_get_entry(nullptr, BUF_SIZE, nullptr));
}

// every failing image must report the same status as image_validate and leave *out alone
static void check_rejected_and_untouched(IMAGE_STATUS expected) {
    Image_Entry entry = sentinel_entry();

    TEST_ASSERT_EQUAL(expected, image_validate(img, BUF_SIZE));
    TEST_ASSERT_EQUAL(expected, image_get_entry(img, BUF_SIZE, &entry));
    assert_entry_untouched(&entry);
}

static void test_entry_of_an_erased_image_is_rejected_and_not_written(void) {
    memset(img, 0xFF, BUF_SIZE);
    check_rejected_and_untouched(IMAGE_ERR_MAGIC);
}

static void test_entry_wrong_version_is_rejected_and_not_written(void) {
    put32(img, OFF_VER, 7u);
    finalize(img);
    check_rejected_and_untouched(IMAGE_ERR_VERSION);
}

static void test_entry_bad_size_is_rejected_and_not_written(void) {
    put32(img, OFF_SIZE, IMG_SIZE - 2u);
    finalize(img);
    check_rejected_and_untouched(IMAGE_ERR_SIZE);
}

static void test_entry_bad_stack_is_rejected_and_not_written(void) {
    put32(img, 0u, 0u);
    finalize(img);
    check_rejected_and_untouched(IMAGE_ERR_STACK);
}

static void test_entry_bad_reset_vector_is_rejected_and_not_written(void) {
    put32(img, 4u, APP_BASE + HDR_END);   // no Thumb bit
    finalize(img);
    check_rejected_and_untouched(IMAGE_ERR_ENTRY);
}

static void test_entry_bad_crc_is_rejected_and_not_written(void) {
    img[0x300u] ^= 0x01u;
    check_rejected_and_untouched(IMAGE_ERR_CRC);
}

static void test_entry_region_too_small_is_rejected_without_reading(void) {
    uint8_t *tiny = malloc(16u);
    TEST_ASSERT_NOT_NULL(tiny);
    memset(tiny, 0xAB, 16u);
    Image_Entry entry = sentinel_entry();

    TEST_ASSERT_EQUAL(IMAGE_ERR_SIZE, image_get_entry(tiny, 16u, &entry));
    assert_entry_untouched(&entry);

    free(tiny);
}

int main(void) {
    UNITY_BEGIN();

    RUN_TEST(test_valid_image_is_accepted);
    RUN_TEST(test_valid_when_flash_region_is_exactly_the_image);
    RUN_TEST(test_validation_does_not_modify_the_image);
    RUN_TEST(test_image_at_an_odd_address_is_accepted);
    RUN_TEST(test_bytes_after_image_size_are_not_covered);
    RUN_TEST(test_app_version_can_be_anything);
    RUN_TEST(test_null_base);
    RUN_TEST(test_region_too_small_for_the_header_is_rejected_without_reading_it);
    RUN_TEST(test_region_one_byte_short_of_the_header_end);
    RUN_TEST(test_never_reads_past_max_size);
    RUN_TEST(test_erased_flash_is_rejected_as_no_magic);
    RUN_TEST(test_all_zero_flash_is_rejected_as_no_magic);
    RUN_TEST(test_wrong_magic);
    RUN_TEST(test_version_zero_and_future_versions_are_rejected);
    RUN_TEST(test_image_size_too_small_for_the_header);
    RUN_TEST(test_image_size_exactly_the_header_end_is_the_smallest_accepted_size);
    RUN_TEST(test_image_size_not_a_multiple_of_four);
    RUN_TEST(test_image_size_larger_than_the_flash_region);
    RUN_TEST(test_image_size_equal_to_the_region_is_accepted);
    RUN_TEST(test_stack_pointer_at_the_top_of_ram_is_accepted);
    RUN_TEST(test_stack_pointer_outside_ram_is_rejected);
    RUN_TEST(test_stack_pointer_must_be_8_byte_aligned);
    RUN_TEST(test_entry_inside_the_code_is_accepted);
    RUN_TEST(test_entry_without_the_thumb_bit_is_rejected);
    RUN_TEST(test_entry_outside_the_image_is_rejected);
    RUN_TEST(test_entry_inside_the_vectors_or_header_is_rejected);
    RUN_TEST(test_any_flipped_bit_in_the_covered_range_is_detected);
    RUN_TEST(test_damage_in_the_code_reports_a_crc_error);
    RUN_TEST(test_damage_in_the_gap_or_header_fields_is_a_crc_error);
    RUN_TEST(test_wrong_stored_crc);
    RUN_TEST(test_the_crc_field_itself_is_not_part_of_what_is_summed);
    RUN_TEST(test_precedence_magic_before_everything);
    RUN_TEST(test_precedence_version_before_size);
    RUN_TEST(test_precedence_size_before_stack);
    RUN_TEST(test_precedence_stack_before_entry);
    RUN_TEST(test_precedence_entry_before_crc);

    RUN_TEST(test_entry_of_a_valid_image);
    RUN_TEST(test_entry_returns_word_0_and_word_1_not_other_words);
    RUN_TEST(test_entry_keeps_the_thumb_bit);
    RUN_TEST(test_entry_does_not_modify_the_image);
    RUN_TEST(test_entry_from_an_image_at_an_odd_address);
    RUN_TEST(test_entry_null_arguments);
    RUN_TEST(test_entry_of_an_erased_image_is_rejected_and_not_written);
    RUN_TEST(test_entry_wrong_version_is_rejected_and_not_written);
    RUN_TEST(test_entry_bad_size_is_rejected_and_not_written);
    RUN_TEST(test_entry_bad_stack_is_rejected_and_not_written);
    RUN_TEST(test_entry_bad_reset_vector_is_rejected_and_not_written);
    RUN_TEST(test_entry_bad_crc_is_rejected_and_not_written);
    RUN_TEST(test_entry_region_too_small_is_rejected_without_reading);

    return UNITY_END();
}
