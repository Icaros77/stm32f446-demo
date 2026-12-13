//
// Created by ateco on 07/12/2026.
//

#ifndef BLINK_PROTOCOL_H
#define BLINK_PROTOCOL_H

#include <stddef.h>
#include <stdint.h>

#include "transport.h"


#define PROTOCOL_HEADER_SIZE 4u
#define PROTOCOL_MAX_PAYLOAD_SIZE 512u
#define PROTOCOL_CRC_SIZE 4u
#define PROTOCOL_START_BYTE 0xA5
#define PROTOCOL_REPLY_BYTE 0x80

#define PROTOCOL_CMD_BYTE_OFFSET 1u


typedef enum : uint8_t {
    PROTOCOL_HELLO = 0x01,
    PROTOCOL_ERASE,
    PROTOCOL_WRITE,
    PROTOCOL_VALIDATE,
    PROTOCOL_BOOT
} PROTOCOL_COMMAND;

typedef enum : uint8_t {
    PROTOCOL_OP_STATE_IDLE = 0u,
    PROTOCOL_OP_STATE_HEADER,
    PROTOCOL_OP_STATE_PAYLOAD,
    PROTOCOL_OP_STATE_CRC,
    //PROTOCOL_STATE_COMPLETE,
} PROTOCOL_OP_STATE;

typedef enum : uint8_t {
    PROTOCOL_OK = 0u,
    PROTOCOL_ERR_NULL
} PROTOCOL_STATUS;

typedef enum : uint8_t {
    PROTOCOL_REPLY_OK = 0u,
    PROTOCOL_REPLY_BAD_CRC,
    PROTOCOL_REPLY_BAD_LENGTH,
    PROTOCOL_REPLY_BAD_COMMAND,
    PROTOCOL_REPLY_HANDLER_FAILED,
    PROTOCOL_REPLY_NOT_READY,
} PROTOCOL_REPLY_STATUS;

typedef enum : uint8_t {
    PROTOCOL_VERSION_ONE = 1u,
} PROTOCOL_VERSION;

typedef enum : uint8_t {
    PROTOCOL_IMAGE_UNVERIFIED = 0u,
    PROTOCOL_IMAGE_VERIFIED,
    PROTOCOL_IMAGE_BOOT_PENDING
} PROTOCOL_IMAGE_STATE;


typedef enum : uint8_t {
    PROTOCOL_HANDLER_OK = 0u,
    PROTOCOL_HANDLER_ERR_NULL,
    PROTOCOL_HANDLER_ERR_FAILED,
} PROTOCOL_HANDLER_STATUS;

typedef enum : uint8_t {
    PROTOCOL_OP_HELLO = 0u,
    PROTOCOL_OP_ERASE,
    PROTOCOL_OP_WRITE,
    PROTOCOL_OP_VALIDATE,
    PROTOCOL_OP_BOOT
} PROTOCOL_OP;

typedef struct {
    PROTOCOL_HANDLER_STATUS status;
    PROTOCOL_OP op;
    uint32_t source;
    uint32_t code;
    uint32_t line;
    union {
        struct { uint32_t offset; size_t len; } write;
        struct { uint32_t sector; } erase;
        struct { uint32_t expected_crc; uint32_t actual_crc; } validate;
        struct { uint32_t sp; uint32_t rv; } boot;
    } info;
} ProtocolHandlerResult_t;

typedef enum : uint8_t {
    PROTOCOL_EVENT_IDLE = 0u,
    PROTOCOL_EVENT_ERR_NULL,
    PROTOCOL_EVENT_ERR_FRAME,
    PROTOCOL_EVENT_HANDLER_FAILED,
} PROTOCOL_EVENT_STATUS;

typedef struct {
    PROTOCOL_EVENT_STATUS status;
    union {
        struct { uint32_t type; } frame_err;
        struct { ProtocolHandlerResult_t result; PROTOCOL_OP op; } handler_err;
    } err;
} ProtocolPollEventResult_t;

typedef struct {
    uint32_t offset;
    size_t len;
    const uint8_t *data;
} ProtocolWriteRequest;

typedef struct {
    void *ctx;
    ProtocolHandlerResult_t (*erase_app)(void *ctx);
    ProtocolHandlerResult_t (*write_app)(void *ctx, const ProtocolWriteRequest *request);
    ProtocolHandlerResult_t (*validate)(void *ctx);
    ProtocolHandlerResult_t (*boot)(void *ctx);
} Protocol_Handlers;

typedef struct {
    uint8_t rx_buf[PROTOCOL_HEADER_SIZE + PROTOCOL_MAX_PAYLOAD_SIZE + PROTOCOL_CRC_SIZE];
    uint32_t last_rx_ms;
    size_t rx_pos;
    PROTOCOL_OP_STATE state;
} Protocol_Reader;


typedef struct {
    uint8_t tx_buf[16];
    size_t tx_len;
    size_t tx_pos;
} Protocol_Writer;

typedef struct {
    const Transport_t *transport;
    const Protocol_Handlers *handlers;
    Protocol_Reader reader;
    Protocol_Writer writer;
    PROTOCOL_IMAGE_STATE state; // Change the enum type meaning?
} Protocol_t;

[[nodiscard]]
PROTOCOL_STATUS protocol_init(
    const Transport_t *transport,
    const Protocol_Handlers *handlers,
    Protocol_t *out
);

[[nodiscard]]
ProtocolPollEventResult_t protocol_poll(Protocol_t *protocol, uint32_t now_ms);



#endif //BLINK_PROTOCOL_H
