//
// Created by ateco on 07/12/2026.
//

#include "protocol.h"

#include <stddef.h>

#include "common.h"

[[nodiscard]]
static bool is_transport_valid(const Transport_t *transport) {

    return transport != nullptr
            && transport->read != nullptr
            && transport->write != nullptr
            && transport->reset != nullptr;
}

[[nodiscard]]
static bool is_protocol_handlers_valid(const Protocol_Handlers *handlers) {

    return handlers != nullptr
            && handlers->erase_app != nullptr
            && handlers->write_app != nullptr
            && handlers->validate != nullptr
            && handlers->boot != nullptr;
}

// We need to return a struct result, not just the size
// each transport then returns this result and here we react on it
[[nodiscard]]
static size_t read_rx(Protocol_t *proto, const size_t requested, const uint32_t now_ms) {

    auto const result = proto->transport->read(
        proto->transport->ctx, &proto->reader.rx_buf[proto->reader.rx_pos], requested
    );

    if (result.bytes_count > 0u) {
        proto->reader.rx_pos += result.bytes_count;
        proto->reader.last_rx_ms = now_ms;
    }

    return result.bytes_count;
}

static void queue_reply(
    Protocol_t *proto,
    const PROTOCOL_COMMAND cmd,
    const PROTOCOL_REPLY_STATUS status,
    const uint8_t *payload,
    const size_t len
) {

    if (len > sizeof proto->writer.tx_buf - 9u) {
        return;
    }

    Protocol_Writer *w = &proto->writer;

    size_t n = 0u;

    w->tx_buf[n++] = PROTOCOL_START_BYTE;
    w->tx_buf[n++] = cmd | PROTOCOL_REPLY_BYTE;
    w->tx_buf[n++] = (uint8_t)(len + 1u);
    w->tx_buf[n++] = (uint8_t)((len + 1u) >> 8);
    w->tx_buf[n++] = (uint8_t)status;

    for (size_t i = 0u; i < len; i++) {
        w->tx_buf[n++] = payload[i];
    }

    const uint32_t crc = common_crc32(&w->tx_buf[1u], n - 1u);

    w->tx_buf[n++] = (uint8_t)crc;
    w->tx_buf[n++] = (uint8_t)(crc >> 8);
    w->tx_buf[n++] = (uint8_t)(crc >> 16);
    w->tx_buf[n++] = (uint8_t)(crc >> 24);

    w->tx_len = n;
    w->tx_pos = 0;
}

static void reset_protocol_reader(Protocol_t *proto) {
    proto->reader.rx_pos = 0u;
    proto->reader.state = PROTOCOL_OP_STATE_IDLE;
}

[[nodiscard]]
static bool flush_tx(Protocol_t *proto) {

    Protocol_Writer *w = &proto->writer;
    while (w->tx_pos < w->tx_len) {
        auto const result = proto->transport->write(
            proto->transport->ctx, &w->tx_buf[w->tx_pos], w->tx_len - w->tx_pos
        );

        if (result.bytes_count == 0u) {
            return false;
        }
        w->tx_pos += result.bytes_count;
    }

    w->tx_pos = 0u;
    w->tx_len = 0u;
    return true;
}

[[nodiscard]]
static uint16_t read_current_payload_size(const Protocol_t *proto) {

    // length is split in 2 uint8_t bytes, position 2 is the first 8 bits, and position 3 is the next 8 bits
    // LE is being used
    return (uint16_t)((uint8_t)proto->reader.rx_buf[2u] | (uint16_t)(proto->reader.rx_buf[3u] << 8u));
}

[[nodiscard]]
static ProtocolPollEventResult_t handle_hello(Protocol_t *proto, const PROTOCOL_COMMAND cmd, const uint16_t size) {

    if (size != 0u) {
        queue_reply(proto, cmd, PROTOCOL_REPLY_BAD_LENGTH, nullptr, 0u);
        return (ProtocolPollEventResult_t) {
            .status = PROTOCOL_EVENT_ERR_FRAME,
            .err.frame_err.type = PROTOCOL_REPLY_BAD_LENGTH
        };
    }

    constexpr uint8_t data[3] = {
        PROTOCOL_VERSION_ONE,
        PROTOCOL_MAX_PAYLOAD_SIZE & 0xFF,
        (uint16_t)PROTOCOL_MAX_PAYLOAD_SIZE >> 8u
    };
    queue_reply(proto, cmd, PROTOCOL_REPLY_OK, data, sizeof data);

    // here we could log that we queued a reply?
    return (ProtocolPollEventResult_t){0};
}

[[nodiscard]]
static ProtocolPollEventResult_t handle_erase(Protocol_t *proto, const PROTOCOL_COMMAND cmd, const uint16_t size) {

    if (size != 0u) {
        queue_reply(proto, cmd, PROTOCOL_REPLY_BAD_LENGTH, nullptr, 0u);
        return (ProtocolPollEventResult_t) {
            .status = PROTOCOL_EVENT_ERR_FRAME,
            .err.frame_err.type = PROTOCOL_REPLY_BAD_LENGTH
        };
    }

    auto const result = proto->handlers->erase_app(proto->handlers->ctx);
    proto->state = PROTOCOL_IMAGE_UNVERIFIED;

    if (result.status != PROTOCOL_HANDLER_OK) {
        queue_reply(proto, cmd, PROTOCOL_REPLY_HANDLER_FAILED, nullptr, 0u);
        return (ProtocolPollEventResult_t) {
            .status = PROTOCOL_EVENT_HANDLER_FAILED,
            .err.handler_err = { .result = result, .op = PROTOCOL_OP_ERASE }
        };
    }

    queue_reply(proto, cmd, PROTOCOL_REPLY_OK, nullptr, 0u);

    return (ProtocolPollEventResult_t){0};
}

[[nodiscard]]
static ProtocolPollEventResult_t handle_write(
    Protocol_t *proto,
    const PROTOCOL_COMMAND cmd,
    const uint16_t size
) {

    if (size <= 4u) {
        queue_reply(proto, cmd, PROTOCOL_REPLY_BAD_LENGTH, nullptr, 0u);
        return (ProtocolPollEventResult_t) {
            .status = PROTOCOL_EVENT_ERR_FRAME,
            .err.frame_err.type = PROTOCOL_REPLY_BAD_LENGTH
        };
    }

    auto const offset = common_read_le_u32(proto->reader.rx_buf, PROTOCOL_HEADER_SIZE);

    proto->state = PROTOCOL_IMAGE_UNVERIFIED;

    auto const request = (ProtocolWriteRequest) {
        .offset = offset,
        .data = &proto->reader.rx_buf[PROTOCOL_HEADER_SIZE + 4u],
        .len = size - 4u
    };

    auto const result = proto->handlers->write_app(proto->handlers->ctx, &request);

    if (result.status != PROTOCOL_HANDLER_OK) {
        queue_reply(proto, cmd, PROTOCOL_REPLY_HANDLER_FAILED, nullptr, 0u);
        return (ProtocolPollEventResult_t) {
            .status = PROTOCOL_EVENT_HANDLER_FAILED,
            .err.handler_err = { .result = result, .op = PROTOCOL_OP_WRITE }
        };
    }

    queue_reply(proto, cmd, PROTOCOL_REPLY_OK, nullptr, 0u);

    return (ProtocolPollEventResult_t){0};
}

[[nodiscard]]
static ProtocolPollEventResult_t handle_validate(Protocol_t *proto, const PROTOCOL_COMMAND cmd, const uint16_t size) {

    if (size != 0u) {
        queue_reply(proto, cmd, PROTOCOL_REPLY_BAD_LENGTH, nullptr, 0u);
        return (ProtocolPollEventResult_t) {
            .status = PROTOCOL_EVENT_ERR_FRAME,
            .err.frame_err.type = PROTOCOL_REPLY_BAD_LENGTH
        };
    }

    auto const result = proto->handlers->validate(proto->handlers->ctx);

    if (result.status != PROTOCOL_HANDLER_OK) {
        proto->state = PROTOCOL_IMAGE_UNVERIFIED;
        queue_reply(proto, cmd, PROTOCOL_REPLY_HANDLER_FAILED, nullptr, 0u);
        return (ProtocolPollEventResult_t) {
            .status = PROTOCOL_EVENT_HANDLER_FAILED,
            .err.handler_err = { .result = result, .op = PROTOCOL_OP_VALIDATE }
        };
    }

    proto->state = PROTOCOL_IMAGE_VERIFIED;
    queue_reply(proto, cmd, PROTOCOL_REPLY_OK, nullptr, 0u);

    return (ProtocolPollEventResult_t){0};
}

[[nodiscard]]
static ProtocolPollEventResult_t handle_boot(Protocol_t *proto, const PROTOCOL_COMMAND cmd, const uint16_t size) {

    if (size != 0u) {
        queue_reply(proto, cmd, PROTOCOL_REPLY_BAD_LENGTH, nullptr, 0u);
        return (ProtocolPollEventResult_t) {
            .status = PROTOCOL_EVENT_ERR_FRAME,
            .err.frame_err.type = PROTOCOL_REPLY_BAD_LENGTH
        };
    }

    if (proto->state != PROTOCOL_IMAGE_VERIFIED) {
        queue_reply(proto, cmd, PROTOCOL_REPLY_NOT_READY, nullptr, 0u);
    } else {
        queue_reply(proto, cmd, PROTOCOL_REPLY_OK, nullptr, 0u);
        proto->state = PROTOCOL_IMAGE_BOOT_PENDING;
    }

    return (ProtocolPollEventResult_t){0};
}

[[nodiscard]]
static ProtocolPollEventResult_t dispatch(Protocol_t *proto) {

    auto const cmd = (PROTOCOL_COMMAND)proto->reader.rx_buf[PROTOCOL_CMD_BYTE_OFFSET];
    auto const size = read_current_payload_size(proto);

    switch (cmd) {
        case PROTOCOL_HELLO : return handle_hello(proto, cmd, size);
        case PROTOCOL_ERASE : return handle_erase(proto, cmd, size);
        case PROTOCOL_WRITE : return handle_write(proto, cmd, size);
        case PROTOCOL_VALIDATE :return handle_validate(proto, cmd, size);
        case PROTOCOL_BOOT : return handle_boot(proto, cmd, size);
        default: {
            queue_reply(proto, cmd, PROTOCOL_REPLY_BAD_COMMAND, nullptr, 0u);
            return (ProtocolPollEventResult_t) {
                .status = PROTOCOL_EVENT_ERR_FRAME,
                .err.frame_err.type = PROTOCOL_REPLY_BAD_COMMAND
            };
        }
    }
}

[[nodiscard]]
PROTOCOL_STATUS protocol_init(
    const Transport_t *transport,
    const Protocol_Handlers *handlers,
    Protocol_t *out
) {

    if (!is_transport_valid(transport) || !is_protocol_handlers_valid(handlers) || out == nullptr) {
        return PROTOCOL_ERR_NULL;
    }

    out->transport = transport;

    out->handlers = handlers;

    out->state = PROTOCOL_IMAGE_UNVERIFIED;

    out->reader.rx_pos = 0;
    out->reader.last_rx_ms = 0;
    out->reader.state = PROTOCOL_OP_STATE_IDLE;

    out->writer.tx_pos = 0;
    out->writer.tx_len = 0;

    return PROTOCOL_OK;
}

[[nodiscard]]
ProtocolPollEventResult_t protocol_poll(Protocol_t *protocol, const uint32_t now_ms) {

    if (protocol == nullptr) {
        return (ProtocolPollEventResult_t) { .status = PROTOCOL_EVENT_ERR_NULL };
    }

    if (!flush_tx(protocol)) {
        return (ProtocolPollEventResult_t){0}; // For now OK, later we will write a "flashing" status
    }

    if (protocol->state == PROTOCOL_IMAGE_BOOT_PENDING) {
        protocol->state = PROTOCOL_IMAGE_VERIFIED;
        // the following function will never return on success
        auto const result = protocol->handlers->boot(protocol->handlers->ctx);

        return (ProtocolPollEventResult_t) {
            .status = PROTOCOL_EVENT_HANDLER_FAILED,
            .err.handler_err = { .result = result, .op = PROTOCOL_OP_BOOT }
        };
    }

    if ( protocol->reader.state != PROTOCOL_OP_STATE_IDLE && (uint32_t)now_ms - (uint32_t)protocol->reader.last_rx_ms > 500u) {
        reset_protocol_reader(protocol);
        protocol->transport->reset(protocol->transport->ctx);
    }

    switch (protocol->reader.state) {
        case PROTOCOL_OP_STATE_IDLE: {

            auto const read_bytes = read_rx(protocol, 1u, now_ms);

            if (read_bytes == 0u) {
                return (ProtocolPollEventResult_t){0};
            }

            const uint8_t rx_byte = protocol->reader.rx_buf[0];

            if (rx_byte != PROTOCOL_START_BYTE) {
                reset_protocol_reader(protocol);
                return (ProtocolPollEventResult_t){0};
            }

            protocol->reader.state = PROTOCOL_OP_STATE_HEADER;

            break;
        }
        case PROTOCOL_OP_STATE_HEADER: {

            auto const read_bytes = read_rx(protocol, PROTOCOL_HEADER_SIZE - protocol->reader.rx_pos, now_ms);

            if (read_bytes == 0u) {
                return (ProtocolPollEventResult_t){0};
            }

            if (protocol->reader.rx_pos != PROTOCOL_HEADER_SIZE) {
                return (ProtocolPollEventResult_t){0};
            }

            auto const payload_size = read_current_payload_size(protocol);

            if (payload_size > PROTOCOL_MAX_PAYLOAD_SIZE) {

                queue_reply(
                    protocol, (PROTOCOL_COMMAND)protocol->reader.rx_buf[1], PROTOCOL_REPLY_BAD_LENGTH, nullptr, 0u
                );
                reset_protocol_reader(protocol);
                protocol->transport->reset(protocol->transport->ctx);
                return (ProtocolPollEventResult_t) {
                    .status = PROTOCOL_EVENT_ERR_FRAME,
                    .err.frame_err.type = PROTOCOL_REPLY_BAD_LENGTH
                };
            }

            if (payload_size == 0u) {
                protocol->reader.state = PROTOCOL_OP_STATE_CRC;
                return (ProtocolPollEventResult_t){0};
            }

            protocol->reader.state = PROTOCOL_OP_STATE_PAYLOAD;

            break;
        };
        case PROTOCOL_OP_STATE_PAYLOAD: {

            auto const payload_size = read_current_payload_size(protocol);

            auto const read_bytes = read_rx(
                protocol, PROTOCOL_HEADER_SIZE + payload_size - protocol->reader.rx_pos, now_ms
            );

            if (read_bytes == 0u) {
                return (ProtocolPollEventResult_t){0};
            }

            if (protocol->reader.rx_pos != PROTOCOL_HEADER_SIZE + payload_size) {
                return (ProtocolPollEventResult_t){0};
            }

            protocol->reader.state = PROTOCOL_OP_STATE_CRC;

            break;
        };
        case PROTOCOL_OP_STATE_CRC: {

            auto const payload_size = read_current_payload_size(protocol);

            auto const read_bytes = read_rx(
                protocol, PROTOCOL_HEADER_SIZE + payload_size + PROTOCOL_CRC_SIZE - protocol->reader.rx_pos, now_ms
            );

            if (read_bytes == 0u) {
                return (ProtocolPollEventResult_t){0};
            }

            if (protocol->reader.rx_pos != (PROTOCOL_HEADER_SIZE + payload_size + PROTOCOL_CRC_SIZE)) {
                return (ProtocolPollEventResult_t){0};
            }

            // We are doing the CRC validation twice, once here and once again in the image_validate
            auto const crc = common_read_le_u32(protocol->reader.rx_buf, PROTOCOL_HEADER_SIZE + payload_size);
            auto const crc_computed = common_crc32(&protocol->reader.rx_buf[1], 3u + payload_size);

            if (crc != crc_computed) {
                queue_reply(
                    protocol, (PROTOCOL_COMMAND)protocol->reader.rx_buf[1], PROTOCOL_REPLY_BAD_CRC, nullptr, 0u
                );

                reset_protocol_reader(protocol);

                return (ProtocolPollEventResult_t) {
                    .status = PROTOCOL_EVENT_ERR_FRAME,
                    .err.frame_err.type = PROTOCOL_REPLY_BAD_CRC
                };
            }

            auto const result = dispatch(protocol);

            reset_protocol_reader(protocol);

            return result;
        };
        default: {
            auto const unknown_state = protocol->reader.state;

            reset_protocol_reader(protocol);

            return (ProtocolPollEventResult_t) {
                .status = PROTOCOL_EVENT_ERR_FRAME,
                .err.frame_err.type = unknown_state
            };
        }
    }

    return (ProtocolPollEventResult_t){0};
}
