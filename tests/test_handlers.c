#include <setjmp.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "handlers.h"
#include "flash.h"
#include "image.h"
#include "log_source.h"

// The handlers connect the protocol to the bootloader's real actions. Everything they call
// (app flash policy, image checks, the jump) is replaced by a recording fake with --wrap, so
// these tests only check the wiring: arguments forwarded unchanged, statuses passed through,
// and above all that boot does not jump unless the image is valid right now.

static size_t erase_calls;
static const Flash_t *erase_flash;
static Flash_Result_t erase_result;

static size_t write_calls;
static const Flash_t *write_flash;
static uint32_t write_offset;
static const uint8_t *write_data;
static size_t write_len;
static Flash_Result_t write_result;

static size_t validate_calls;
static const uint8_t *validate_base;
static size_t validate_size;
static IMAGE_STATUS validate_result;

static size_t entry_calls;
static const uint8_t *entry_base;
static size_t entry_size;
static IMAGE_STATUS entry_result;
static Image_Entry entry_value;

static size_t hook_calls;
static void *hook_ctx_seen;
static size_t calls_at_hook;       // jump_calls seen when the hook ran: the hook must come first
static int hook_marker;            // the hook's own context, only its address matters
static uint8_t app_image[16];      // stands in for the app region: only its address and size are used

static size_t jump_calls;
static Image_Entry jump_entry;
static jmp_buf jump_env;

Flash_Result_t __wrap_bootloader_erase_app(const Flash_t *flash) {
    erase_calls++;
    erase_flash = flash;
    return erase_result;
}

Flash_Result_t __wrap_bootloader_write_app(const Flash_t *flash, const uint32_t offset, const uint8_t *data, const size_t len) {
    write_calls++;
    write_flash = flash;
    write_offset = offset;
    write_data = data;
    write_len = len;
    return write_result;
}

IMAGE_STATUS __wrap_image_validate(const uint8_t *base, const size_t max_size) {
    validate_calls++;
    validate_base = base;
    validate_size = max_size;
    return validate_result;
}

IMAGE_STATUS __wrap_image_get_entry(const uint8_t *base, const size_t max_size, Image_Entry *out) {
    entry_calls++;
    entry_base = base;
    entry_size = max_size;
    if (entry_result == IMAGE_OK) {
        *out = entry_value;
    }
    return entry_result;
}

static void fake_before_boot(void *hook_ctx) {
    hook_calls++;
    hook_ctx_seen = hook_ctx;
    calls_at_hook = jump_calls;
}

static Flash_Result_t flash_failure(const FLASH_OP op, const FLASH_STATUS status) {
    return (Flash_Result_t) {.status = status, .operation = op, .line = 1u};
}

// The real one never returns, so the fake leaves through longjmp, like the real jump leaves.
void __wrap_bootloader_jump(const Image_Entry entry) {
    jump_calls++;
    jump_entry = entry;
    longjmp(jump_env, 1);
}

static Flash_t flash;
static Bootloader_Ctx ctx;
static Protocol_Handlers h;
static uint8_t data[8];

void setUp(void) {
    erase_calls = 0u;
    erase_flash = nullptr;
    erase_result = (Flash_Result_t) {.status = FLASH_OK, .operation = FLASH_OP_ERASE};

    write_calls = 0u;
    write_flash = nullptr;
    write_offset = 0xDEADBEEFu;
    write_data = nullptr;
    write_len = 0xDEADBEEFu;
    write_result = (Flash_Result_t) {.status = FLASH_OK, .operation = FLASH_OP_PROGRAM};

    validate_calls = 0u;
    validate_base = nullptr;
    validate_size = 0u;
    validate_result = IMAGE_OK;

    entry_calls = 0u;
    entry_base = nullptr;
    entry_size = 0u;
    entry_result = IMAGE_OK;
    entry_value.sp.value = 0x20020000u;
    entry_value.rv.value = 0x08010201u;

    hook_calls = 0u;
    hook_ctx_seen = nullptr;
    calls_at_hook = 0xFFFFu;

    jump_calls = 0u;
    jump_entry.sp.value = 0u;
    jump_entry.rv.value = 0u;

    memset(&ctx, 0, sizeof ctx);
    ctx.flash = &flash;
    ctx.app_base = app_image;
    ctx.app_flash_size = sizeof app_image;
    ctx.before_boot = (Hook_t) {.fn = fake_before_boot, .ctx = &hook_marker};
    memset(&h, 0, sizeof h);
    TEST_ASSERT_EQUAL(HANDLER_OK, bootloader_handlers_init(&ctx, &h));
}

void tearDown(void) {}

static ProtocolHandlerResult_t boot_result;

// boot only comes back when it did not jump, so boot_result is that failure
static void call_boot(const Protocol_Handlers *handlers) {
    memset(&boot_result, 0, sizeof boot_result);
    if (setjmp(jump_env) == 0) {
        boot_result = handlers->boot(handlers->ctx);
    }
}

// ---- what a result must look like ----

static void expect_ok(const ProtocolHandlerResult_t *result) {
    TEST_ASSERT_EQUAL(PROTOCOL_HANDLER_OK, result->status);
}

// the handler could not even start: a null pointer, reported by the handler layer itself
static void expect_null(const ProtocolHandlerResult_t *result, const PROTOCOL_OP op) {
    TEST_ASSERT_EQUAL(PROTOCOL_HANDLER_ERR_NULL, result->status);
    TEST_ASSERT_EQUAL(op, result->op);
    TEST_ASSERT_EQUAL_UINT32(HANDLER_LOG_ID, result->source);
}

// the action failed: the module that failed and its own status are in the result
static void expect_failed(
    const ProtocolHandlerResult_t *result, const PROTOCOL_OP op, const uint32_t source, const uint32_t code
) {
    TEST_ASSERT_EQUAL(PROTOCOL_HANDLER_ERR_FAILED, result->status);
    TEST_ASSERT_EQUAL(op, result->op);
    TEST_ASSERT_EQUAL_UINT32(source, result->source);
    TEST_ASSERT_EQUAL_UINT32(code, result->code);
}

// ---- init ----

void test_init_fills_every_slot(void) {
    TEST_ASSERT_EQUAL_PTR(&ctx, h.ctx);
    TEST_ASSERT_NOT_NULL(h.erase_app);
    TEST_ASSERT_NOT_NULL(h.write_app);
    TEST_ASSERT_NOT_NULL(h.validate);
    TEST_ASSERT_NOT_NULL(h.boot);
}

void test_init_accepts_what_protocol_init_requires(void) {
    // The table must be complete enough for protocol_init to accept it (all four non-NULL).
    TEST_ASSERT_TRUE(h.erase_app && h.write_app && h.validate && h.boot);
}

void test_init_null_ctx(void) {
    Protocol_Handlers out;
    memset(&out, 0xAB, sizeof out);
    TEST_ASSERT_EQUAL(HANDLER_ERR_NULL, bootloader_handlers_init(nullptr, &out));
    TEST_ASSERT_EQUAL_HEX8(0xAB, ((uint8_t *)&out)[0]);   // untouched
}

void test_init_null_flash(void) {
    Bootloader_Ctx bad = { .flash = nullptr };
    Protocol_Handlers out;
    memset(&out, 0xAB, sizeof out);
    TEST_ASSERT_EQUAL(HANDLER_ERR_NULL, bootloader_handlers_init(&bad, &out));
    TEST_ASSERT_EQUAL_HEX8(0xAB, ((uint8_t *)&out)[0]);
}

void test_init_null_out(void) {
    TEST_ASSERT_EQUAL(HANDLER_ERR_NULL, bootloader_handlers_init(&ctx, nullptr));
}

// ---- erase ----

void test_erase_forwards_the_flash_handle(void) {
    ProtocolHandlerResult_t result = h.erase_app(h.ctx);

    expect_ok(&result);
    TEST_ASSERT_EQUAL_size_t(1u, erase_calls);
    TEST_ASSERT_EQUAL_PTR(&flash, erase_flash);
}

void test_erase_passes_status_through(void) {
    erase_result = flash_failure(FLASH_OP_ERASE, FLASH_ERR_TIMEOUT);
    erase_result.erase.sector = 6u;

    ProtocolHandlerResult_t result = h.erase_app(h.ctx);

    expect_failed(&result, PROTOCOL_OP_ERASE, FLASH_LOG_ID, FLASH_ERR_TIMEOUT);
    TEST_ASSERT_EQUAL_UINT32(6u, result.info.erase.sector);     // which sector the driver gave up on
}

void test_erase_null_ctx_touches_nothing(void) {
    ProtocolHandlerResult_t result = h.erase_app(nullptr);

    expect_null(&result, PROTOCOL_OP_ERASE);
    TEST_ASSERT_EQUAL_size_t(0u, erase_calls);
}

// ---- write ----

void test_write_forwards_everything(void) {
    const ProtocolWriteRequest request = { .offset = 0x1234u, .len = sizeof data, .data = data };

    ProtocolHandlerResult_t result = h.write_app(h.ctx, &request);

    expect_ok(&result);
    TEST_ASSERT_EQUAL_size_t(1u, write_calls);
    TEST_ASSERT_EQUAL_PTR(&flash, write_flash);
    TEST_ASSERT_EQUAL_HEX32(0x1234u, write_offset);
    TEST_ASSERT_EQUAL_PTR(data, write_data);
    TEST_ASSERT_EQUAL_size_t(sizeof data, write_len);
}

void test_write_passes_status_through(void) {
    write_result = flash_failure(FLASH_OP_PROGRAM, FLASH_ERR_RANGE);
    const ProtocolWriteRequest request = { .offset = 0x40u, .len = sizeof data, .data = data };

    ProtocolHandlerResult_t result = h.write_app(h.ctx, &request);

    expect_failed(&result, PROTOCOL_OP_WRITE, FLASH_LOG_ID, FLASH_ERR_RANGE);
    TEST_ASSERT_EQUAL_UINT32(0x40u, result.info.write.offset);
    TEST_ASSERT_EQUAL_UINT32(sizeof data, result.info.write.len);
}

void test_write_null_ctx_touches_nothing(void) {
    const ProtocolWriteRequest request = { .offset = 0u, .len = sizeof data, .data = data };

    ProtocolHandlerResult_t result = h.write_app(nullptr, &request);

    expect_null(&result, PROTOCOL_OP_WRITE);
    TEST_ASSERT_EQUAL_size_t(0u, write_calls);
}

void test_write_null_data_touches_nothing(void) {
    const ProtocolWriteRequest request = { .offset = 0u, .len = sizeof data, .data = nullptr };

    ProtocolHandlerResult_t result = h.write_app(h.ctx, &request);

    expect_null(&result, PROTOCOL_OP_WRITE);
    TEST_ASSERT_EQUAL_size_t(0u, write_calls);
}

void test_write_null_request_touches_nothing(void) {
    ProtocolHandlerResult_t result = h.write_app(h.ctx, nullptr);

    expect_null(&result, PROTOCOL_OP_WRITE);
    TEST_ASSERT_EQUAL_size_t(0u, write_calls);
}

// ---- validate ----

void test_validate_checks_the_whole_app_region(void) {
    ProtocolHandlerResult_t result = h.validate(h.ctx);

    expect_ok(&result);
    TEST_ASSERT_EQUAL_size_t(1u, validate_calls);
    TEST_ASSERT_EQUAL_PTR(app_image, validate_base);
    TEST_ASSERT_EQUAL_size_t(sizeof app_image, validate_size);
}

void test_validate_passes_every_error_through(void) {
    const IMAGE_STATUS errors[] = {
        IMAGE_ERR_NULL, IMAGE_ERR_MAGIC, IMAGE_ERR_VERSION, IMAGE_ERR_SIZE,
        IMAGE_ERR_STACK, IMAGE_ERR_ENTRY, IMAGE_ERR_CRC,
    };
    for (size_t i = 0; i < sizeof errors / sizeof errors[0]; i++) {
        validate_result = errors[i];

        ProtocolHandlerResult_t result = h.validate(h.ctx);

        expect_failed(&result, PROTOCOL_OP_VALIDATE, IMAGE_LOG_ID, errors[i]);
    }
}

void test_validate_null_ctx_touches_nothing(void) {
    ProtocolHandlerResult_t result = h.validate(nullptr);

    expect_null(&result, PROTOCOL_OP_VALIDATE);
    TEST_ASSERT_EQUAL_size_t(0u, validate_calls);
}

// ---- boot ----

void test_boot_jumps_with_the_entry_of_a_valid_image(void) {
    call_boot(&h);
    TEST_ASSERT_EQUAL_size_t(1u, jump_calls);
    TEST_ASSERT_EQUAL_HEX32(0x20020000u, jump_entry.sp.value);
    TEST_ASSERT_EQUAL_HEX32(0x08010201u, jump_entry.rv.value);
}

void test_boot_reads_the_entry_from_the_app_region(void) {
    call_boot(&h);
    TEST_ASSERT_EQUAL_PTR(app_image, entry_base);
    TEST_ASSERT_EQUAL_size_t(sizeof app_image, entry_size);
}

void test_boot_revalidates_instead_of_trusting_the_earlier_finish(void) {
    // validate said OK earlier, but the image is checked again right before the jump.
    ProtocolHandlerResult_t validated = h.validate(h.ctx);
    expect_ok(&validated);
    entry_result = IMAGE_ERR_CRC;
    call_boot(&h);
    TEST_ASSERT_EQUAL_size_t(1u, entry_calls);
    TEST_ASSERT_EQUAL_size_t(0u, jump_calls);
}

void test_boot_never_jumps_on_any_image_error(void) {
    const IMAGE_STATUS errors[] = {
        IMAGE_ERR_NULL, IMAGE_ERR_MAGIC, IMAGE_ERR_VERSION, IMAGE_ERR_SIZE,
        IMAGE_ERR_STACK, IMAGE_ERR_ENTRY, IMAGE_ERR_CRC,
    };
    for (size_t i = 0; i < sizeof errors / sizeof errors[0]; i++) {
        entry_result = errors[i];
        call_boot(&h);

        TEST_ASSERT_EQUAL_size_t(0u, jump_calls);
        expect_failed(&boot_result, PROTOCOL_OP_BOOT, IMAGE_LOG_ID, errors[i]);
    }
}

void test_boot_returns_to_the_caller_when_the_image_is_bad(void) {
    entry_result = IMAGE_ERR_MAGIC;
    bool returned = false;
    ProtocolHandlerResult_t result = {0};
    if (setjmp(jump_env) == 0) {
        result = h.boot(h.ctx);
        returned = true;
    }
    TEST_ASSERT_TRUE(returned);   // no hang, so the host can erase and upload again
    expect_failed(&result, PROTOCOL_OP_BOOT, IMAGE_LOG_ID, IMAGE_ERR_MAGIC);
}

void test_boot_runs_the_before_boot_hook_before_the_jump(void) {
    call_boot(&h);
    TEST_ASSERT_EQUAL_size_t(1u, hook_calls);
    TEST_ASSERT_EQUAL_PTR(&hook_marker, hook_ctx_seen);     // the hook gets its own context back
    TEST_ASSERT_EQUAL_size_t(0u, calls_at_hook);            // the jump had not happened yet
    TEST_ASSERT_EQUAL_size_t(1u, jump_calls);
}

void test_boot_leaves_the_hook_alone_when_the_image_is_bad(void) {
    // The bootloader keeps talking to the host after a failed boot, so what the hook shuts down must stay up.
    entry_result = IMAGE_ERR_CRC;
    call_boot(&h);
    TEST_ASSERT_EQUAL_size_t(0u, hook_calls);
}

void test_boot_without_a_hook_still_jumps(void) {
    ctx.before_boot = (Hook_t) {0};
    call_boot(&h);
    TEST_ASSERT_EQUAL_size_t(1u, jump_calls);
}

void test_boot_null_ctx_does_nothing(void) {
    ProtocolHandlerResult_t result = {0};
    if (setjmp(jump_env) == 0) {
        result = h.boot(nullptr);
    }
    expect_null(&result, PROTOCOL_OP_BOOT);
    TEST_ASSERT_EQUAL_size_t(0u, entry_calls);
    TEST_ASSERT_EQUAL_size_t(0u, jump_calls);
    TEST_ASSERT_EQUAL_size_t(0u, hook_calls);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_init_fills_every_slot);
    RUN_TEST(test_init_accepts_what_protocol_init_requires);
    RUN_TEST(test_init_null_ctx);
    RUN_TEST(test_init_null_flash);
    RUN_TEST(test_init_null_out);
    RUN_TEST(test_erase_forwards_the_flash_handle);
    RUN_TEST(test_erase_passes_status_through);
    RUN_TEST(test_erase_null_ctx_touches_nothing);
    RUN_TEST(test_write_forwards_everything);
    RUN_TEST(test_write_passes_status_through);
    RUN_TEST(test_write_null_ctx_touches_nothing);
    RUN_TEST(test_write_null_data_touches_nothing);
    RUN_TEST(test_write_null_request_touches_nothing);
    RUN_TEST(test_validate_checks_the_whole_app_region);
    RUN_TEST(test_validate_passes_every_error_through);
    RUN_TEST(test_validate_null_ctx_touches_nothing);
    RUN_TEST(test_boot_jumps_with_the_entry_of_a_valid_image);
    RUN_TEST(test_boot_reads_the_entry_from_the_app_region);
    RUN_TEST(test_boot_revalidates_instead_of_trusting_the_earlier_finish);
    RUN_TEST(test_boot_never_jumps_on_any_image_error);
    RUN_TEST(test_boot_returns_to_the_caller_when_the_image_is_bad);
    RUN_TEST(test_boot_runs_the_before_boot_hook_before_the_jump);
    RUN_TEST(test_boot_leaves_the_hook_alone_when_the_image_is_bad);
    RUN_TEST(test_boot_without_a_hook_still_jumps);
    RUN_TEST(test_boot_null_ctx_does_nothing);
    return UNITY_END();
}
