#include <stdint.h>
#include <stddef.h>
#include <string.h>

#include "unity.h"
#include "common.h"

void setUp(void) {}
void tearDown(void) {}

// Independent reference: the slowest, most literal CRC-32 (bit by bit, reflected
// polynomial 0xEDB88320, init and final XOR 0xFFFFFFFF). It is the same algorithm as
// zlib.crc32, so the driver must agree with it whatever technique it uses inside.
static uint32_t reference_crc32(const uint8_t *data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;

    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];

        for (int bit = 0; bit < 8; bit++) {
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
        }
    }

    return ~crc;
}

// deterministic pseudo-random bytes (xorshift), so failures are reproducible
static void fill_pattern(uint8_t *buf, size_t len, uint32_t seed) {
    uint32_t x = seed;

    for (size_t i = 0; i < len; i++) {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        buf[i] = (uint8_t)x;
    }
}

// ---- known values (generated with Python's zlib.crc32) ----

static void test_check_value_123456789(void) {
    const uint8_t data[] = "123456789";

    TEST_ASSERT_EQUAL_HEX32(0xCBF43926u, common_crc32(data, 9u));
}

static void test_empty_input_is_zero(void) {
    const uint8_t data[1] = {0};

    TEST_ASSERT_EQUAL_HEX32(0x00000000u, common_crc32(data, 0u));
}

static void test_null_with_zero_length_is_zero(void) {
    TEST_ASSERT_EQUAL_HEX32(0x00000000u, common_crc32(nullptr, 0u));
}

static void test_single_bytes(void) {
    const uint8_t zero = 0x00u;
    const uint8_t a = 'a';

    TEST_ASSERT_EQUAL_HEX32(0xD202EF8Du, common_crc32(&zero, 1u));
    TEST_ASSERT_EQUAL_HEX32(0xE8B7BE43u, common_crc32(&a, 1u));
}

static void test_short_text(void) {
    const uint8_t abc[] = "abc";

    TEST_ASSERT_EQUAL_HEX32(0x352441C2u, common_crc32(abc, 3u));
}

static void test_longer_text(void) {
    const char *s = "The quick brown fox jumps over the lazy dog";

    TEST_ASSERT_EQUAL_HEX32(0x414FA339u, common_crc32((const uint8_t *)s, strlen(s)));
}

static void test_32_zero_bytes(void) {
    const uint8_t data[32] = {0};

    TEST_ASSERT_EQUAL_HEX32(0x190A55ADu, common_crc32(data, sizeof data));
}

static void test_32_ff_bytes(void) {
    uint8_t data[32];
    memset(data, 0xFF, sizeof data);

    TEST_ASSERT_EQUAL_HEX32(0xFF6CAB0Bu, common_crc32(data, sizeof data));
}

static void test_all_256_byte_values(void) {
    uint8_t data[256];

    for (size_t i = 0; i < sizeof data; i++) {
        data[i] = (uint8_t)i;
    }

    TEST_ASSERT_EQUAL_HEX32(0x29058C73u, common_crc32(data, sizeof data));
}

// ---- against the reference, on many lengths ----

static void test_matches_reference_for_every_length_up_to_300(void) {
    uint8_t data[300];
    fill_pattern(data, sizeof data, 0x1234ABCDu);

    for (size_t len = 0u; len <= sizeof data; len++) {
        TEST_ASSERT_EQUAL_HEX32(reference_crc32(data, len), common_crc32(data, len));
    }
}

static void test_matches_reference_on_a_realistic_image_size(void) {
    static uint8_t image[16u * 1024u + 3u];  // not a multiple of 4 on purpose
    fill_pattern(image, sizeof image, 0xC0FFEE11u);

    TEST_ASSERT_EQUAL_HEX32(reference_crc32(image, sizeof image), common_crc32(image, sizeof image));
}

static void test_a_flipped_bit_changes_the_crc(void) {
    uint8_t data[64];
    fill_pattern(data, sizeof data, 7u);

    const uint32_t good = common_crc32(data, sizeof data);

    for (size_t byte = 0u; byte < sizeof data; byte++) {
        for (uint8_t bit = 0u; bit < 8u; bit++) {
            data[byte] ^= (uint8_t)(1u << bit);
            TEST_ASSERT_NOT_EQUAL_HEX32(good, common_crc32(data, sizeof data));
            data[byte] ^= (uint8_t)(1u << bit);
        }
    }
}

static void test_input_is_not_modified(void) {
    uint8_t data[40];
    uint8_t copy[40];
    fill_pattern(data, sizeof data, 99u);
    memcpy(copy, data, sizeof data);

    (void)common_crc32(data, sizeof data);

    TEST_ASSERT_EQUAL_MEMORY(copy, data, sizeof data);
}

// ---- common_crc32_update: continues from the FINISHED crc of the earlier bytes ----

static void test_update_from_zero_equals_crc32(void) {
    const uint8_t data[] = "123456789";

    TEST_ASSERT_EQUAL_HEX32(common_crc32(data, 9u), common_crc32_update(0u, data, 9u));
    TEST_ASSERT_EQUAL_HEX32(0xCBF43926u, common_crc32_update(0u, data, 9u));
}

static void test_update_with_nothing_returns_the_crc_unchanged(void) {
    const uint8_t data[1] = {0};

    TEST_ASSERT_EQUAL_HEX32(0u, common_crc32_update(0u, data, 0u));
    TEST_ASSERT_EQUAL_HEX32(0xCBF43926u, common_crc32_update(0xCBF43926u, nullptr, 0u));
    TEST_ASSERT_EQUAL_HEX32(0xDEADBEEFu, common_crc32_update(0xDEADBEEFu, data, 0u));
}

static void test_split_at_every_position_equals_one_call(void) {
    uint8_t data[100];
    fill_pattern(data, sizeof data, 0xBEEF1234u);

    const uint32_t whole = common_crc32(data, sizeof data);

    for (size_t cut = 0u; cut <= sizeof data; cut++) {
        const uint32_t first = common_crc32(data, cut);
        const uint32_t both = common_crc32_update(first, data + cut, sizeof data - cut);

        TEST_ASSERT_EQUAL_HEX32(whole, both);
    }
}

static void test_split_into_many_small_pieces(void) {
    uint8_t data[257];
    fill_pattern(data, sizeof data, 5u);

    const uint32_t whole = common_crc32(data, sizeof data);

    // chunks of 1, 2, 3, ... bytes
    uint32_t crc = 0u;
    size_t pos = 0u;
    size_t chunk = 1u;

    while (pos < sizeof data) {
        const size_t n = (sizeof data - pos < chunk) ? sizeof data - pos : chunk;

        crc = common_crc32_update(crc, data + pos, n);
        pos += n;
        chunk++;
    }

    TEST_ASSERT_EQUAL_HEX32(whole, crc);
}

// ---- the bootloader's use: CRC over an image, skipping the 4-byte crc field ----

static void test_image_crc_skipping_the_crc_field(void) {
    enum { SIZE = 0x300, CRC_OFFSET = 0x20C };

    uint8_t image[SIZE];
    fill_pattern(image, sizeof image, 0xA11CE5u);

    // what the host script does: zero the field, then crc everything
    memset(&image[CRC_OFFSET], 0x00, 4u);
    const uint32_t expected = common_crc32(image, sizeof image);

    // what the bootloader does: two ranges around the field; the field's own contents
    // are different and must not matter...
    image[CRC_OFFSET + 0] = 0xDE;
    image[CRC_OFFSET + 1] = 0xAD;
    image[CRC_OFFSET + 2] = 0xBE;
    image[CRC_OFFSET + 3] = 0xEF;

    const uint8_t hole[4] = {0, 0, 0, 0};
    uint32_t crc = common_crc32(image, CRC_OFFSET);
    crc = common_crc32_update(crc, hole, sizeof hole);
    crc = common_crc32_update(crc, &image[CRC_OFFSET + 4], SIZE - (CRC_OFFSET + 4));

    TEST_ASSERT_EQUAL_HEX32(expected, crc);
}

static void test_bytes_outside_the_range_are_ignored(void) {
    uint8_t data[16];
    fill_pattern(data, sizeof data, 3u);

    const uint32_t first_8 = common_crc32(data, 8u);

    data[8] ^= 0xFFu;  // beyond the range

    TEST_ASSERT_EQUAL_HEX32(first_8, common_crc32(data, 8u));
}

int main(void) {
    UNITY_BEGIN();

    RUN_TEST(test_check_value_123456789);
    RUN_TEST(test_empty_input_is_zero);
    RUN_TEST(test_null_with_zero_length_is_zero);
    RUN_TEST(test_single_bytes);
    RUN_TEST(test_short_text);
    RUN_TEST(test_longer_text);
    RUN_TEST(test_32_zero_bytes);
    RUN_TEST(test_32_ff_bytes);
    RUN_TEST(test_all_256_byte_values);
    RUN_TEST(test_matches_reference_for_every_length_up_to_300);
    RUN_TEST(test_matches_reference_on_a_realistic_image_size);
    RUN_TEST(test_a_flipped_bit_changes_the_crc);
    RUN_TEST(test_input_is_not_modified);
    RUN_TEST(test_update_from_zero_equals_crc32);
    RUN_TEST(test_update_with_nothing_returns_the_crc_unchanged);
    RUN_TEST(test_split_at_every_position_equals_one_call);
    RUN_TEST(test_split_into_many_small_pieces);
    RUN_TEST(test_image_crc_skipping_the_crc_field);
    RUN_TEST(test_bytes_outside_the_range_are_ignored);

    return UNITY_END();
}
