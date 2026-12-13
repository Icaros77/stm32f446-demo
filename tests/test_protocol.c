#include <stdint.h>
#include <stddef.h>
#include <string.h>

#include "unity.h"
#include "protocol.h"
#include "flash.h"
#include "image.h"
#include "log_source.h"

// Protocol spec used by these tests (request and reply share one frame shape):
//
//   A5 | cmd | len (u16 LE) | payload (len bytes) | crc32 (u32 LE, over cmd, len and payload)
//
//   reply: cmd = request cmd | 0x80, payload[0] = status, then optional data
//   HELLO reply data: protocol version (1 byte) + max payload size (u16 LE)
//   WRITE payload: offset (u32 LE) + at least one data byte
//   ERASE / FINISH / BOOT / HELLO: payload must be empty
//   BOOT is refused until FINISH succeeded, and ERASE or WRITE take that back
//   a length above PROTOCOL_MAX_PAYLOAD_SIZE is refused as soon as the header is in,
//   and the transport is reset; a half frame older than 500 ms is dropped (transport reset)

#define REPLY_FLAG 0x80u
#define ST_OK 0x00u
#define ST_BAD_CRC 0x01u
#define ST_BAD_LENGTH 0x02u
#define ST_BAD_COMMAND 0x03u
#define ST_HANDLER_FAILED 0x04u
#define ST_NOT_READY 0x05u
#define VERSION 1u
#define TIMEOUT_MS 500u

#define CMD_HELLO PROTOCOL_HELLO
#define CMD_ERASE PROTOCOL_ERASE
#define CMD_WRITE PROTOCOL_WRITE
#define CMD_FINISH PROTOCOL_VALIDATE
#define CMD_BOOT PROTOCOL_BOOT

#define MAX_FRAME (PROTOCOL_HEADER_SIZE + PROTOCOL_MAX_PAYLOAD_SIZE + PROTOCOL_CRC_SIZE)

// ---- independent CRC-32 reference (same as zlib.crc32) ----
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

// ---- fake transport: the test plays the host ----
typedef struct {
    uint8_t rx[4096];
    size_t rx_len;
    size_t rx_pos;
    size_t max_read;        // bytes handed out per read call

    uint8_t tx[4096];
    size_t tx_len;
    size_t max_write;       // bytes accepted per write call
    size_t refuse_writes;   // the next N write calls accept nothing

    int resets;
    int read_calls;
} Fake_Transport;

static Fake_Transport t;

static Transport_Result_t fake_read(void *ctx, uint8_t *buf, size_t len) {
    TEST_ASSERT_EQUAL_PTR(&t, ctx);
    t.read_calls++;

    size_t n = t.rx_len - t.rx_pos;
    if (n > len) { n = len; }
    if (n > t.max_read) { n = t.max_read; }

    memcpy(buf, &t.rx[t.rx_pos], n);
    t.rx_pos += n;
    return (Transport_Result_t){ .bytes_count = (uint32_t)n, .status = TRANSPORT_OK };
}

static Transport_Result_t fake_write(void *ctx, const uint8_t *data, size_t len) {
    TEST_ASSERT_EQUAL_PTR(&t, ctx);

    if (t.refuse_writes > 0u) {
        t.refuse_writes--;
        return (Transport_Result_t){ .bytes_count = 0u, .status = TRANSPORT_OK };
    }

    size_t n = len < t.max_write ? len : t.max_write;
    TEST_ASSERT_TRUE(t.tx_len + n <= sizeof t.tx);
    memcpy(&t.tx[t.tx_len], data, n);
    t.tx_len += n;
    return (Transport_Result_t){ .bytes_count = (uint32_t)n, .status = TRANSPORT_OK };
}

static Transport_Result_t fake_reset(void *ctx) {
    TEST_ASSERT_EQUAL_PTR(&t, ctx);
    t.resets++;
    t.rx_pos = t.rx_len;    // a reset drops whatever the transport still holds
    return (Transport_Result_t){ .bytes_count = 0u, .status = TRANSPORT_OK };
}

// ---- fake handlers: record what the protocol asked for ----
typedef struct {
    int erase_calls;
    int write_calls;
    int validate_calls;
    int boot_calls;

    ProtocolHandlerResult_t erase_result;
    ProtocolHandlerResult_t write_result;
    ProtocolHandlerResult_t validate_result;
    ProtocolHandlerResult_t boot_result;      // boot only returns when it failed

    uint32_t write_offset;
    uint8_t write_data[PROTOCOL_MAX_PAYLOAD_SIZE];
    size_t write_len;

    size_t tx_len_at_boot;  // how much of the reply was already out when boot ran
} Fake_Handlers;

static Fake_Handlers h;

static ProtocolHandlerResult_t fake_erase(void *ctx) {
    TEST_ASSERT_EQUAL_PTR(&h, ctx);
    h.erase_calls++;
    return h.erase_result;
}

static ProtocolHandlerResult_t fake_write_app(void *ctx, const ProtocolWriteRequest *request) {
    TEST_ASSERT_EQUAL_PTR(&h, ctx);
    TEST_ASSERT_NOT_NULL(request);
    TEST_ASSERT_TRUE(request->len <= sizeof h.write_data);
    h.write_calls++;
    h.write_offset = request->offset;
    h.write_len = request->len;
    memcpy(h.write_data, request->data, request->len);
    return h.write_result;
}

static ProtocolHandlerResult_t fake_validate(void *ctx) {
    TEST_ASSERT_EQUAL_PTR(&h, ctx);
    h.validate_calls++;
    return h.validate_result;
}

static ProtocolHandlerResult_t fake_boot(void *ctx) {
    TEST_ASSERT_EQUAL_PTR(&h, ctx);
    h.boot_calls++;
    h.tx_len_at_boot = t.tx_len;
    return h.boot_result;
}

// what protocol_poll reported while the test ran: how many events, and the first one
static int events;
static ProtocolPollEventResult_t first_event;

static Transport_t transport;
static Protocol_Handlers handlers;
static Protocol_t proto;

void setUp(void) {
    memset(&t, 0, sizeof t);
    memset(&h, 0, sizeof h);
    t.max_read = SIZE_MAX;
    t.max_write = SIZE_MAX;
    events = 0;
    memset(&first_event, 0, sizeof first_event);

    transport = (Transport_t){ .ctx = &t, .read = fake_read, .write = fake_write, .reset = fake_reset };
    handlers = (Protocol_Handlers){
        .ctx = &h, .erase_app = fake_erase, .write_app = fake_write_app,
        .validate = fake_validate, .boot = fake_boot
    };

    memset(&proto, 0, sizeof proto);
    TEST_ASSERT_EQUAL(PROTOCOL_OK, protocol_init(&transport, &handlers, &proto));
}

void tearDown(void) {}

// ---- helpers ----

// a handler result as the real handlers build it when an action fails
static ProtocolHandlerResult_t failed(const PROTOCOL_OP op, const uint32_t source, const uint32_t code) {
    return (ProtocolHandlerResult_t) {
        .status = PROTOCOL_HANDLER_ERR_FAILED, .op = op, .source = source, .code = code
    };
}

static size_t build_frame(uint8_t *out, uint8_t cmd, const uint8_t *payload, uint16_t len) {
    out[0] = PROTOCOL_START_BYTE;
    out[1] = cmd;
    out[2] = (uint8_t)(len & 0xFFu);
    out[3] = (uint8_t)(len >> 8);

    if (len > 0u) { memcpy(&out[4], payload, len); }

    const uint32_t crc = reference_crc32(&out[1], 3u + len);
    out[4u + len] = (uint8_t)crc;
    out[5u + len] = (uint8_t)(crc >> 8);
    out[6u + len] = (uint8_t)(crc >> 16);
    out[7u + len] = (uint8_t)(crc >> 24);
    return 8u + len;
}

static void feed(const uint8_t *bytes, size_t n) {
    TEST_ASSERT_TRUE(t.rx_len + n <= sizeof t.rx);
    memcpy(&t.rx[t.rx_len], bytes, n);
    t.rx_len += n;
}

static void feed_frame(uint8_t cmd, const uint8_t *payload, uint16_t len) {
    uint8_t frame[MAX_FRAME];
    feed(frame, build_frame(frame, cmd, payload, len));
}

// polls until the protocol has nothing left to do (bounded, so a bug cannot hang the test)
static void poll_all(uint32_t now_ms) {
    for (int i = 0; i < 6000; i++) {
        ProtocolPollEventResult_t event = protocol_poll(&proto, now_ms);

        if (event.status != PROTOCOL_EVENT_IDLE) {
            if (events == 0) { first_event = event; }
            events++;
        }
    }
}

// feeds one frame, polls, and returns
static void run_frame(uint8_t cmd, const uint8_t *payload, uint16_t len) {
    feed_frame(cmd, payload, len);
    poll_all(0u);
}

static void expect_frame_event(const uint32_t type) {
    TEST_ASSERT_EQUAL_INT(1, events);
    TEST_ASSERT_EQUAL(PROTOCOL_EVENT_ERR_FRAME, first_event.status);
    TEST_ASSERT_EQUAL_UINT32(type, first_event.err.frame_err.type);
}

static void expect_handler_event(const PROTOCOL_OP op, const uint32_t source, const uint32_t code) {
    TEST_ASSERT_EQUAL_INT(1, events);
    TEST_ASSERT_EQUAL(PROTOCOL_EVENT_HANDLER_FAILED, first_event.status);
    TEST_ASSERT_EQUAL(op, first_event.err.handler_err.op);
    TEST_ASSERT_EQUAL_UINT32(source, first_event.err.handler_err.result.source);
    TEST_ASSERT_EQUAL_UINT32(code, first_event.err.handler_err.result.code);
}

// the bytes sent so far must be exactly this reply (or these replies back to back)
static size_t expect_reply_at(size_t at, uint8_t cmd, uint8_t status, const uint8_t *data, uint16_t data_len) {
    uint8_t payload[8];
    TEST_ASSERT_TRUE(data_len + 1u <= sizeof payload);

    payload[0] = status;
    if (data_len > 0u) { memcpy(&payload[1], data, data_len); }

    uint8_t expected[16];
    const size_t n = build_frame(expected, (uint8_t)(cmd | REPLY_FLAG), payload, (uint16_t)(data_len + 1u));

    TEST_ASSERT_TRUE_MESSAGE(t.tx_len >= at + n, "reply is missing or too short");
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, &t.tx[at], n);
    return at + n;
}

static void expect_reply(uint8_t cmd, uint8_t status) {
    const size_t end = expect_reply_at(0u, cmd, status, nullptr, 0u);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(end, t.tx_len, "extra bytes after the reply");
}

static void expect_no_handler_calls(void) {
    TEST_ASSERT_EQUAL_INT(0, h.erase_calls);
    TEST_ASSERT_EQUAL_INT(0, h.write_calls);
    TEST_ASSERT_EQUAL_INT(0, h.validate_calls);
    TEST_ASSERT_EQUAL_INT(0, h.boot_calls);
}

static void make_ready_to_boot(void) {
    run_frame(CMD_FINISH, nullptr, 0u);
    t.tx_len = 0u;
    TEST_ASSERT_EQUAL_INT(1, h.validate_calls);
}

// ============================ init ============================

void test_init_rejects_null_arguments(void) {
    Protocol_t p;
    TEST_ASSERT_EQUAL(PROTOCOL_ERR_NULL, protocol_init(nullptr, &handlers, &p));
    TEST_ASSERT_EQUAL(PROTOCOL_ERR_NULL, protocol_init(&transport, nullptr, &p));
    TEST_ASSERT_EQUAL(PROTOCOL_ERR_NULL, protocol_init(&transport, &handlers, nullptr));
}

void test_init_rejects_missing_transport_functions(void) {
    Protocol_t p;

    Transport_t bad = transport;
    bad.read = nullptr;
    TEST_ASSERT_EQUAL(PROTOCOL_ERR_NULL, protocol_init(&bad, &handlers, &p));

    bad = transport;
    bad.write = nullptr;
    TEST_ASSERT_EQUAL(PROTOCOL_ERR_NULL, protocol_init(&bad, &handlers, &p));

    bad = transport;
    bad.reset = nullptr;
    TEST_ASSERT_EQUAL(PROTOCOL_ERR_NULL, protocol_init(&bad, &handlers, &p));
}

void test_init_rejects_missing_handlers(void) {
    Protocol_t p;

    Protocol_Handlers bad = handlers;
    bad.erase_app = nullptr;
    TEST_ASSERT_EQUAL(PROTOCOL_ERR_NULL, protocol_init(&transport, &bad, &p));

    bad = handlers;
    bad.write_app = nullptr;
    TEST_ASSERT_EQUAL(PROTOCOL_ERR_NULL, protocol_init(&transport, &bad, &p));

    bad = handlers;
    bad.validate = nullptr;
    TEST_ASSERT_EQUAL(PROTOCOL_ERR_NULL, protocol_init(&transport, &bad, &p));

    bad = handlers;
    bad.boot = nullptr;
    TEST_ASSERT_EQUAL(PROTOCOL_ERR_NULL, protocol_init(&transport, &bad, &p));
}

void test_init_accepts_null_contexts(void) {
    // a stateless transport or handler set has no context, that is legitimate
    Protocol_t p;
    Transport_t tr = transport;
    Protocol_Handlers hd = handlers;
    tr.ctx = nullptr;
    hd.ctx = nullptr;
    TEST_ASSERT_EQUAL(PROTOCOL_OK, protocol_init(&tr, &hd, &p));
}

void test_init_failure_leaves_output_untouched(void) {
    Protocol_t p;
    memset(&p, 0xCD, sizeof p);
    Protocol_t before;
    memcpy(&before, &p, sizeof p);

    Transport_t bad = transport;
    bad.write = nullptr;
    TEST_ASSERT_EQUAL(PROTOCOL_ERR_NULL, protocol_init(&bad, &handlers, &p));
    TEST_ASSERT_EQUAL_MEMORY(&before, &p, sizeof p);
}

void test_poll_with_no_data_does_nothing(void) {
    poll_all(0u);
    poll_all(1000000u);
    TEST_ASSERT_EQUAL_UINT32(0u, t.tx_len);
    TEST_ASSERT_EQUAL_INT(0, t.resets);
    expect_no_handler_calls();
}

// ============================ HELLO ============================

void test_hello_reports_version_and_max_payload(void) {
    run_frame(CMD_HELLO, nullptr, 0u);

    const uint8_t data[] = { VERSION, (uint8_t)(PROTOCOL_MAX_PAYLOAD_SIZE & 0xFFu), (uint8_t)(PROTOCOL_MAX_PAYLOAD_SIZE >> 8) };
    const size_t end = expect_reply_at(0u, CMD_HELLO, ST_OK, data, sizeof data);
    TEST_ASSERT_EQUAL_UINT32(end, t.tx_len);
    expect_no_handler_calls();
}

void test_hello_with_payload_is_bad_length(void) {
    const uint8_t junk[] = { 1u };
    run_frame(CMD_HELLO, junk, 1u);
    expect_reply(CMD_HELLO, ST_BAD_LENGTH);
}

// ============================ ERASE ============================

void test_erase_calls_handler_once_and_acks(void) {
    run_frame(CMD_ERASE, nullptr, 0u);

    TEST_ASSERT_EQUAL_INT(1, h.erase_calls);
    expect_reply(CMD_ERASE, ST_OK);
}

void test_erase_handler_failure_is_reported(void) {
    h.erase_result = failed(PROTOCOL_OP_ERASE, FLASH_LOG_ID, FLASH_ERR_TIMEOUT);
    run_frame(CMD_ERASE, nullptr, 0u);

    TEST_ASSERT_EQUAL_INT(1, h.erase_calls);
    expect_reply(CMD_ERASE, ST_HANDLER_FAILED);
    expect_handler_event(PROTOCOL_OP_ERASE, FLASH_LOG_ID, FLASH_ERR_TIMEOUT);
}

void test_erase_with_payload_is_bad_length_and_does_not_erase(void) {
    const uint8_t junk[] = { 1u, 2u };
    run_frame(CMD_ERASE, junk, 2u);

    expect_reply(CMD_ERASE, ST_BAD_LENGTH);
    expect_no_handler_calls();
    expect_frame_event(PROTOCOL_REPLY_BAD_LENGTH);
}

// the erase takes seconds: no reply may be sent before the handler returned
static ProtocolHandlerResult_t erase_checks_silence(void *ctx) {
    (void)ctx;
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0u, t.tx_len, "replied before the erase finished");
    h.erase_calls++;
    return (ProtocolHandlerResult_t){0};
}

void test_erase_replies_only_after_the_handler_returns(void) {
    handlers.erase_app = erase_checks_silence;
    run_frame(CMD_ERASE, nullptr, 0u);

    TEST_ASSERT_EQUAL_INT(1, h.erase_calls);
    expect_reply(CMD_ERASE, ST_OK);
}

// ============================ WRITE ============================

void test_write_passes_offset_and_data_to_handler(void) {
    const uint8_t payload[] = { 0x40u, 0x23u, 0x01u, 0x00u,  0xDEu, 0xADu, 0xBEu, 0xEFu, 0x01u, 0x02u, 0x03u, 0x04u };
    run_frame(CMD_WRITE, payload, sizeof payload);

    TEST_ASSERT_EQUAL_INT(1, h.write_calls);
    TEST_ASSERT_EQUAL_HEX32(0x00012340u, h.write_offset);     // little-endian, first 4 bytes
    TEST_ASSERT_EQUAL_UINT32(8u, h.write_len);                // the rest
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&payload[4], h.write_data, 8u);
    expect_reply(CMD_WRITE, ST_OK);
}

void test_write_offset_uses_all_four_bytes(void) {
    const uint8_t payload[] = { 0x04u, 0x03u, 0x02u, 0x01u,  0xAAu, 0xBBu, 0xCCu, 0xDDu };
    run_frame(CMD_WRITE, payload, sizeof payload);

    TEST_ASSERT_EQUAL_HEX32(0x01020304u, h.write_offset);
}

void test_write_accepts_the_largest_payload(void) {
    uint8_t payload[PROTOCOL_MAX_PAYLOAD_SIZE];
    for (size_t i = 0; i < sizeof payload; i++) { payload[i] = (uint8_t)(i * 7u + 3u); }
    payload[0] = 0u; payload[1] = 1u; payload[2] = 0u; payload[3] = 0u;     // offset 0x100

    run_frame(CMD_WRITE, payload, (uint16_t)sizeof payload);

    TEST_ASSERT_EQUAL_INT(1, h.write_calls);
    TEST_ASSERT_EQUAL_HEX32(0x100u, h.write_offset);
    TEST_ASSERT_EQUAL_UINT32(PROTOCOL_MAX_PAYLOAD_SIZE - 4u, h.write_len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&payload[4], h.write_data, PROTOCOL_MAX_PAYLOAD_SIZE - 4u);
    expect_reply(CMD_WRITE, ST_OK);
}

void test_write_without_data_is_bad_length(void) {
    const uint8_t payload[] = { 0u, 0u, 0u, 0u, 0xFFu };

    for (uint16_t len = 0u; len <= 4u; len++) {
        setUp();
        run_frame(CMD_WRITE, payload, len);

        expect_reply(CMD_WRITE, ST_BAD_LENGTH);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, h.write_calls, "short WRITE reached the handler");
    }
}

void test_write_handler_failure_is_reported(void) {
    h.write_result = failed(PROTOCOL_OP_WRITE, FLASH_LOG_ID, FLASH_ERR_RANGE);
    const uint8_t payload[] = { 0u, 0u, 0u, 0u, 1u, 2u, 3u, 4u };
    run_frame(CMD_WRITE, payload, sizeof payload);

    TEST_ASSERT_EQUAL_INT(1, h.write_calls);
    expect_reply(CMD_WRITE, ST_HANDLER_FAILED);
    expect_handler_event(PROTOCOL_OP_WRITE, FLASH_LOG_ID, FLASH_ERR_RANGE);
}

// ============================ FINISH and BOOT ============================

void test_finish_validates_and_acks(void) {
    run_frame(CMD_FINISH, nullptr, 0u);

    TEST_ASSERT_EQUAL_INT(1, h.validate_calls);
    expect_reply(CMD_FINISH, ST_OK);
    TEST_ASSERT_EQUAL_INT(0, h.boot_calls);
}

void test_finish_reports_invalid_image(void) {
    h.validate_result = failed(PROTOCOL_OP_VALIDATE, IMAGE_LOG_ID, IMAGE_ERR_CRC);
    run_frame(CMD_FINISH, nullptr, 0u);

    TEST_ASSERT_EQUAL_INT(1, h.validate_calls);
    expect_reply(CMD_FINISH, ST_HANDLER_FAILED);
    expect_handler_event(PROTOCOL_OP_VALIDATE, IMAGE_LOG_ID, IMAGE_ERR_CRC);
}

void test_finish_with_payload_is_bad_length(void) {
    const uint8_t junk[] = { 9u };
    run_frame(CMD_FINISH, junk, 1u);

    expect_reply(CMD_FINISH, ST_BAD_LENGTH);
    expect_no_handler_calls();
}

void test_boot_before_finish_is_refused(void) {
    run_frame(CMD_BOOT, nullptr, 0u);

    expect_reply(CMD_BOOT, ST_NOT_READY);
    TEST_ASSERT_EQUAL_INT(0, h.boot_calls);
}

void test_boot_after_failed_finish_is_refused(void) {
    h.validate_result = failed(PROTOCOL_OP_VALIDATE, IMAGE_LOG_ID, IMAGE_ERR_CRC);
    run_frame(CMD_FINISH, nullptr, 0u);
    t.tx_len = 0u;

    run_frame(CMD_BOOT, nullptr, 0u);
    expect_reply(CMD_BOOT, ST_NOT_READY);
    TEST_ASSERT_EQUAL_INT(0, h.boot_calls);
}

void test_boot_after_finish_replies_first_then_boots(void) {
    make_ready_to_boot();
    run_frame(CMD_BOOT, nullptr, 0u);

    TEST_ASSERT_EQUAL_INT(1, h.boot_calls);
    expect_reply(CMD_BOOT, ST_OK);
    // the reply has to be on the wire before boot runs: boot never returns on the real chip
    TEST_ASSERT_EQUAL_UINT32(t.tx_len, h.tx_len_at_boot);
}

void test_boot_with_payload_is_bad_length(void) {
    make_ready_to_boot();
    const uint8_t junk[] = { 1u };
    run_frame(CMD_BOOT, junk, 1u);

    expect_reply(CMD_BOOT, ST_BAD_LENGTH);
    TEST_ASSERT_EQUAL_INT(0, h.boot_calls);
}

void test_erase_after_finish_takes_the_ready_flag_back(void) {
    make_ready_to_boot();
    run_frame(CMD_ERASE, nullptr, 0u);
    t.tx_len = 0u;

    run_frame(CMD_BOOT, nullptr, 0u);
    expect_reply(CMD_BOOT, ST_NOT_READY);
    TEST_ASSERT_EQUAL_INT(0, h.boot_calls);
}

void test_write_after_finish_takes_the_ready_flag_back(void) {
    make_ready_to_boot();
    const uint8_t payload[] = { 0u, 0u, 0u, 0u, 1u, 2u, 3u, 4u };
    run_frame(CMD_WRITE, payload, sizeof payload);
    t.tx_len = 0u;

    run_frame(CMD_BOOT, nullptr, 0u);
    expect_reply(CMD_BOOT, ST_NOT_READY);
    TEST_ASSERT_EQUAL_INT(0, h.boot_calls);
}

void test_failed_erase_also_takes_the_ready_flag_back(void) {
    make_ready_to_boot();
    h.erase_result = failed(PROTOCOL_OP_ERASE, FLASH_LOG_ID, FLASH_ERR_TIMEOUT);
    run_frame(CMD_ERASE, nullptr, 0u);
    t.tx_len = 0u;

    run_frame(CMD_BOOT, nullptr, 0u);
    expect_reply(CMD_BOOT, ST_NOT_READY);
    TEST_ASSERT_EQUAL_INT(0, h.boot_calls);
}

void test_failed_finish_after_good_finish_clears_the_flag(void) {
    make_ready_to_boot();
    h.validate_result = failed(PROTOCOL_OP_VALIDATE, IMAGE_LOG_ID, IMAGE_ERR_CRC);
    run_frame(CMD_FINISH, nullptr, 0u);
    t.tx_len = 0u;

    run_frame(CMD_BOOT, nullptr, 0u);
    expect_reply(CMD_BOOT, ST_NOT_READY);
    TEST_ASSERT_EQUAL_INT(0, h.boot_calls);
}

void test_hello_does_not_clear_the_ready_flag(void) {
    make_ready_to_boot();
    run_frame(CMD_HELLO, nullptr, 0u);
    t.tx_len = 0u;

    run_frame(CMD_BOOT, nullptr, 0u);
    expect_reply(CMD_BOOT, ST_OK);
    TEST_ASSERT_EQUAL_INT(1, h.boot_calls);
}

// ============================ poll events ============================

void test_valid_frames_raise_no_event(void) {
    run_frame(CMD_HELLO, nullptr, 0u);
    run_frame(CMD_ERASE, nullptr, 0u);

    TEST_ASSERT_EQUAL_INT(0, events);
}

void test_poll_without_a_protocol_reports_null(void) {
    ProtocolPollEventResult_t event = protocol_poll(nullptr, 0u);

    TEST_ASSERT_EQUAL(PROTOCOL_EVENT_ERR_NULL, event.status);
}

void test_boot_that_returns_is_reported_as_a_failed_boot(void) {
    make_ready_to_boot();
    h.boot_result = failed(PROTOCOL_OP_BOOT, IMAGE_LOG_ID, IMAGE_ERR_CRC);
    events = 0;
    run_frame(CMD_BOOT, nullptr, 0u);

    expect_handler_event(PROTOCOL_OP_BOOT, IMAGE_LOG_ID, IMAGE_ERR_CRC);
}

// ============================ framing errors ============================

void test_bad_crc_is_rejected_and_nothing_runs(void) {
    uint8_t frame[MAX_FRAME];
    const size_t n = build_frame(frame, CMD_ERASE, nullptr, 0u);
    frame[n - 1u] ^= 0x01u;                 // one bit wrong in the CRC
    feed(frame, n);
    poll_all(0u);

    expect_reply(CMD_ERASE, ST_BAD_CRC);
    expect_no_handler_calls();
    expect_frame_event(PROTOCOL_REPLY_BAD_CRC);
}

void test_corrupted_payload_is_rejected(void) {
    const uint8_t payload[] = { 0u, 0u, 0u, 0u, 1u, 2u, 3u, 4u };
    uint8_t frame[MAX_FRAME];
    const size_t n = build_frame(frame, CMD_WRITE, payload, sizeof payload);
    frame[6] ^= 0x10u;                      // a payload bit flipped in transit
    feed(frame, n);
    poll_all(0u);

    expect_reply(CMD_WRITE, ST_BAD_CRC);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, h.write_calls, "corrupt data reached the flash");
}

void test_crc_covers_the_command_byte(void) {
    uint8_t frame[MAX_FRAME];
    const size_t n = build_frame(frame, CMD_HELLO, nullptr, 0u);
    frame[1] = CMD_ERASE;                   // the command changed, the CRC did not
    feed(frame, n);
    poll_all(0u);

    expect_reply(CMD_ERASE, ST_BAD_CRC);
    TEST_ASSERT_EQUAL_INT(0, h.erase_calls);
}

void test_unknown_commands_are_refused(void) {
    const uint8_t unknown[] = { 0x00u, 0x06u, 0x7Fu, 0x81u, 0xFFu };

    for (size_t i = 0; i < sizeof unknown; i++) {
        setUp();
        run_frame(unknown[i], nullptr, 0u);

        const size_t end = expect_reply_at(0u, unknown[i], ST_BAD_COMMAND, nullptr, 0u);
        TEST_ASSERT_EQUAL_UINT32(end, t.tx_len);
        expect_no_handler_calls();
        expect_frame_event(PROTOCOL_REPLY_BAD_COMMAND);
    }
}

void test_oversized_length_is_refused_before_the_payload_arrives(void) {
    // only the 4 header bytes are sent: the refusal must not wait for 513 more bytes
    const uint8_t header[] = {
        PROTOCOL_START_BYTE, CMD_WRITE,
        (uint8_t)((PROTOCOL_MAX_PAYLOAD_SIZE + 1u) & 0xFFu), (uint8_t)((PROTOCOL_MAX_PAYLOAD_SIZE + 1u) >> 8)
    };
    feed(header, sizeof header);
    poll_all(0u);

    expect_reply(CMD_WRITE, ST_BAD_LENGTH);
    TEST_ASSERT_EQUAL_INT(1, t.resets);
    expect_no_handler_calls();
    expect_frame_event(PROTOCOL_REPLY_BAD_LENGTH);
}

void test_huge_length_is_refused(void) {
    const uint8_t header[] = { PROTOCOL_START_BYTE, CMD_WRITE, 0xFFu, 0xFFu };
    feed(header, sizeof header);
    poll_all(0u);

    expect_reply(CMD_WRITE, ST_BAD_LENGTH);
    expect_no_handler_calls();
}

void test_protocol_recovers_after_an_oversized_frame(void) {
    const uint8_t header[] = { PROTOCOL_START_BYTE, CMD_WRITE, 0xFFu, 0xFFu };
    feed(header, sizeof header);
    poll_all(0u);
    t.tx_len = 0u;

    run_frame(CMD_ERASE, nullptr, 0u);
    TEST_ASSERT_EQUAL_INT(1, h.erase_calls);
    expect_reply(CMD_ERASE, ST_OK);
}

void test_protocol_recovers_after_a_bad_crc(void) {
    uint8_t frame[MAX_FRAME];
    const size_t n = build_frame(frame, CMD_ERASE, nullptr, 0u);
    frame[n - 2u] ^= 0x80u;
    feed(frame, n);
    poll_all(0u);
    t.tx_len = 0u;

    run_frame(CMD_ERASE, nullptr, 0u);
    TEST_ASSERT_EQUAL_INT(1, h.erase_calls);
    expect_reply(CMD_ERASE, ST_OK);
}

void test_noise_before_the_start_byte_is_skipped(void) {
    const uint8_t noise[] = { 0x00u, 0xFFu, 0x13u, 0x7Eu, 0x00u };
    feed(noise, sizeof noise);
    run_frame(CMD_ERASE, nullptr, 0u);

    TEST_ASSERT_EQUAL_INT(1, h.erase_calls);
    expect_reply(CMD_ERASE, ST_OK);
}

void test_noise_alone_causes_no_reply(void) {
    const uint8_t noise[] = { 0x00u, 0xFFu, 0x13u, 0x7Eu, 0x00u };
    feed(noise, sizeof noise);
    poll_all(0u);

    TEST_ASSERT_EQUAL_UINT32(0u, t.tx_len);
    expect_no_handler_calls();
}

// ============================ delivery ============================

void test_frame_works_however_the_bytes_are_chunked(void) {
    const size_t chunks[] = { 1u, 2u, 3u, 5u, 7u, 64u, 1000u };
    uint8_t payload[100];
    for (size_t i = 0; i < sizeof payload; i++) { payload[i] = (uint8_t)(255u - i); }
    payload[0] = 0x10u; payload[1] = 0u; payload[2] = 0u; payload[3] = 0u;

    for (size_t c = 0; c < sizeof chunks / sizeof chunks[0]; c++) {
        setUp();
        t.max_read = chunks[c];
        run_frame(CMD_WRITE, payload, sizeof payload);

        TEST_ASSERT_EQUAL_INT_MESSAGE(1, h.write_calls, "one frame must give exactly one handler call");
        TEST_ASSERT_EQUAL_HEX32(0x10u, h.write_offset);
        TEST_ASSERT_EQUAL_UINT32(96u, h.write_len);
        TEST_ASSERT_EQUAL_HEX8_ARRAY(&payload[4], h.write_data, 96u);
        expect_reply(CMD_WRITE, ST_OK);
    }
}

void test_frame_split_across_polls_gives_one_reply(void) {
    uint8_t frame[MAX_FRAME];
    const size_t n = build_frame(frame, CMD_ERASE, nullptr, 0u);

    for (size_t i = 0; i < n; i++) {
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, h.erase_calls, "acted before the frame was complete");
        feed(&frame[i], 1u);
        poll_all(0u);
    }

    TEST_ASSERT_EQUAL_INT(1, h.erase_calls);
    expect_reply(CMD_ERASE, ST_OK);
}

void test_two_frames_in_a_row_are_both_answered_in_order(void) {
    feed_frame(CMD_ERASE, nullptr, 0u);
    feed_frame(CMD_FINISH, nullptr, 0u);
    poll_all(0u);

    TEST_ASSERT_EQUAL_INT(1, h.erase_calls);
    TEST_ASSERT_EQUAL_INT(1, h.validate_calls);

    const size_t after_first = expect_reply_at(0u, CMD_ERASE, ST_OK, nullptr, 0u);
    const size_t end = expect_reply_at(after_first, CMD_FINISH, ST_OK, nullptr, 0u);
    TEST_ASSERT_EQUAL_UINT32(end, t.tx_len);
}

void test_reply_survives_a_transport_that_takes_one_byte_at_a_time(void) {
    t.max_write = 1u;
    const uint8_t data[] = { VERSION, (uint8_t)(PROTOCOL_MAX_PAYLOAD_SIZE & 0xFFu), (uint8_t)(PROTOCOL_MAX_PAYLOAD_SIZE >> 8) };
    run_frame(CMD_HELLO, nullptr, 0u);

    const size_t end = expect_reply_at(0u, CMD_HELLO, ST_OK, data, sizeof data);
    TEST_ASSERT_EQUAL_UINT32(end, t.tx_len);
}

void test_reply_survives_a_transport_that_is_busy_for_a_while(void) {
    t.refuse_writes = 50u;
    t.max_write = 3u;
    run_frame(CMD_ERASE, nullptr, 0u);

    TEST_ASSERT_EQUAL_INT(1, h.erase_calls);
    expect_reply(CMD_ERASE, ST_OK);
}

void test_busy_transport_never_repeats_or_drops_reply_bytes(void) {
    t.max_write = 2u;
    run_frame(CMD_FINISH, nullptr, 0u);
    run_frame(CMD_ERASE, nullptr, 0u);

    const size_t first = expect_reply_at(0u, CMD_FINISH, ST_OK, nullptr, 0u);
    const size_t end = expect_reply_at(first, CMD_ERASE, ST_OK, nullptr, 0u);
    TEST_ASSERT_EQUAL_UINT32(end, t.tx_len);
}

// ============================ timeout ============================

static void feed_first_bytes_of_hello(size_t count) {
    uint8_t frame[MAX_FRAME];
    (void)build_frame(frame, CMD_ERASE, nullptr, 0u);
    feed(frame, count);
}

void test_half_frame_is_dropped_after_the_timeout(void) {
    feed_first_bytes_of_hello(3u);
    poll_all(1000u);

    poll_all(1000u + TIMEOUT_MS);               // exactly at the limit: still waiting
    TEST_ASSERT_EQUAL_INT(0, t.resets);

    poll_all(1000u + TIMEOUT_MS + 1u);          // past it: dropped
    TEST_ASSERT_EQUAL_INT(1, t.resets);
    TEST_ASSERT_EQUAL_UINT32(0u, t.tx_len);
    expect_no_handler_calls();
}

void test_timeout_resets_only_once(void) {
    feed_first_bytes_of_hello(3u);
    poll_all(0u);
    poll_all(10000u);
    poll_all(20000u);
    TEST_ASSERT_EQUAL_INT(1, t.resets);
}

void test_protocol_works_after_a_timeout(void) {
    feed_first_bytes_of_hello(3u);
    poll_all(0u);
    poll_all(TIMEOUT_MS + 100u);

    // the stale 3 bytes are gone, a new frame is parsed from scratch
    feed_frame(CMD_ERASE, nullptr, 0u);
    poll_all(TIMEOUT_MS + 100u);

    TEST_ASSERT_EQUAL_INT(1, h.erase_calls);
    expect_reply(CMD_ERASE, ST_OK);
}

void test_timeout_counts_from_the_last_byte_not_the_first(void) {
    uint8_t frame[MAX_FRAME];
    const size_t n = build_frame(frame, CMD_ERASE, nullptr, 0u);

    // a slow but steady sender: every byte arrives 400 ms after the one before
    uint32_t now = 0u;
    for (size_t i = 0; i < n; i++) {
        feed(&frame[i], 1u);
        poll_all(now);
        now += 400u;
    }

    TEST_ASSERT_EQUAL_INT(0, t.resets);
    TEST_ASSERT_EQUAL_INT(1, h.erase_calls);
    expect_reply(CMD_ERASE, ST_OK);
}

void test_idle_protocol_never_times_out(void) {
    poll_all(0u);
    poll_all(0x7FFFFFFFu);
    poll_all(0xFFFFFFFFu);
    TEST_ASSERT_EQUAL_INT(0, t.resets);
}

void test_timeout_survives_the_millisecond_counter_wrapping(void) {
    feed_first_bytes_of_hello(3u);
    poll_all(0xFFFFFF00u);

    poll_all(0x00000010u);                      // 272 ms later, across the wrap: no timeout
    TEST_ASSERT_EQUAL_INT(0, t.resets);

    poll_all(0x00000100u);                      // 512 ms later: timeout
    TEST_ASSERT_EQUAL_INT(1, t.resets);
}

void test_a_finished_frame_is_not_affected_by_a_late_poll(void) {
    // the whole frame arrived, then the main loop was busy for a long time
    feed_frame(CMD_ERASE, nullptr, 0u);
    poll_all(0u);
    t.tx_len = 0u;
    poll_all(100000u);

    TEST_ASSERT_EQUAL_INT(0, t.resets);
    TEST_ASSERT_EQUAL_UINT32(0u, t.tx_len);
    TEST_ASSERT_EQUAL_INT(1, h.erase_calls);
}

// run only the tests that match -n / -f <substring> (Unity only does this by itself with a generated runner)
#undef RUN_TEST
#define RUN_TEST(fn) \
    do { \
        Unity.CurrentTestName = #fn; \
        if (UnityTestMatches()) { UnityDefaultTestRun(fn, #fn, __LINE__); } \
    } while (0)

int main(int argc, char **argv) {
    UNITY_BEGIN();

    if (UnityParseOptions(argc, argv) != 0) {
        return 1;
    }


    RUN_TEST(test_init_rejects_null_arguments);
    RUN_TEST(test_init_rejects_missing_transport_functions);
    RUN_TEST(test_init_rejects_missing_handlers);
    RUN_TEST(test_init_accepts_null_contexts);
    RUN_TEST(test_init_failure_leaves_output_untouched);
    RUN_TEST(test_poll_with_no_data_does_nothing);
    RUN_TEST(test_valid_frames_raise_no_event);
    RUN_TEST(test_poll_without_a_protocol_reports_null);
    RUN_TEST(test_boot_that_returns_is_reported_as_a_failed_boot);

    RUN_TEST(test_hello_reports_version_and_max_payload);
    RUN_TEST(test_hello_with_payload_is_bad_length);

    RUN_TEST(test_erase_calls_handler_once_and_acks);
    RUN_TEST(test_erase_handler_failure_is_reported);
    RUN_TEST(test_erase_with_payload_is_bad_length_and_does_not_erase);
    RUN_TEST(test_erase_replies_only_after_the_handler_returns);

    RUN_TEST(test_write_passes_offset_and_data_to_handler);
    RUN_TEST(test_write_offset_uses_all_four_bytes);
    RUN_TEST(test_write_accepts_the_largest_payload);
    RUN_TEST(test_write_without_data_is_bad_length);
    RUN_TEST(test_write_handler_failure_is_reported);

    RUN_TEST(test_finish_validates_and_acks);
    RUN_TEST(test_finish_reports_invalid_image);
    RUN_TEST(test_finish_with_payload_is_bad_length);
    RUN_TEST(test_boot_before_finish_is_refused);
    RUN_TEST(test_boot_after_failed_finish_is_refused);
    RUN_TEST(test_boot_after_finish_replies_first_then_boots);
    RUN_TEST(test_boot_with_payload_is_bad_length);
    RUN_TEST(test_erase_after_finish_takes_the_ready_flag_back);
    RUN_TEST(test_write_after_finish_takes_the_ready_flag_back);
    RUN_TEST(test_failed_erase_also_takes_the_ready_flag_back);
    RUN_TEST(test_failed_finish_after_good_finish_clears_the_flag);
    RUN_TEST(test_hello_does_not_clear_the_ready_flag);

    RUN_TEST(test_bad_crc_is_rejected_and_nothing_runs);
    RUN_TEST(test_corrupted_payload_is_rejected);
    RUN_TEST(test_crc_covers_the_command_byte);
    RUN_TEST(test_unknown_commands_are_refused);
    RUN_TEST(test_oversized_length_is_refused_before_the_payload_arrives);
    RUN_TEST(test_huge_length_is_refused);
    RUN_TEST(test_protocol_recovers_after_an_oversized_frame);
    RUN_TEST(test_protocol_recovers_after_a_bad_crc);
    RUN_TEST(test_noise_before_the_start_byte_is_skipped);
    RUN_TEST(test_noise_alone_causes_no_reply);

    RUN_TEST(test_frame_works_however_the_bytes_are_chunked);
    RUN_TEST(test_frame_split_across_polls_gives_one_reply);
    RUN_TEST(test_two_frames_in_a_row_are_both_answered_in_order);
    RUN_TEST(test_reply_survives_a_transport_that_takes_one_byte_at_a_time);
    RUN_TEST(test_reply_survives_a_transport_that_is_busy_for_a_while);
    RUN_TEST(test_busy_transport_never_repeats_or_drops_reply_bytes);

    RUN_TEST(test_half_frame_is_dropped_after_the_timeout);
    RUN_TEST(test_timeout_resets_only_once);
    RUN_TEST(test_protocol_works_after_a_timeout);
    RUN_TEST(test_timeout_counts_from_the_last_byte_not_the_first);
    RUN_TEST(test_idle_protocol_never_times_out);
    RUN_TEST(test_timeout_survives_the_millisecond_counter_wrapping);
    RUN_TEST(test_a_finished_frame_is_not_affected_by_a_late_poll);

    return UNITY_END();
}
