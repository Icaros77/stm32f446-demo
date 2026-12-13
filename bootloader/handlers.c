//
// Created by ateco on 08/12/2026.
//


#include "handlers.h"

#include "log_source.h"

#include "protocol.h"

#include "bootloader.h"
#include "uart.h"


[[nodiscard]]
static ProtocolHandlerResult_t handler_erase(void *ctx) {

    if (ctx == nullptr) {
        return (ProtocolHandlerResult_t) {
            .status = PROTOCOL_HANDLER_ERR_NULL,
            .op = PROTOCOL_OP_ERASE,
            .source = HANDLER_LOG_ID,
            .code = PROTOCOL_ERR_NULL, // Need to think about what exactly code should be
            .line = __LINE__
            // currently null ptr do not have specific union field
        };
    }

    const Bootloader_Ctx *c = ctx;

    auto const result = bootloader_erase_app(c->flash);

    if (result.status != FLASH_OK) {
        return (ProtocolHandlerResult_t) {
            .status = PROTOCOL_HANDLER_ERR_FAILED,
            .op = PROTOCOL_OP_ERASE,
            .source = FLASH_LOG_ID,
            .code = result.status,
            .line = __LINE__,
            .info.erase.sector = result.erase.sector
        };
    }

    return (ProtocolHandlerResult_t) {0};
}

[[nodiscard]]
static ProtocolHandlerResult_t handler_write(
    void *ctx,
    const ProtocolWriteRequest *request
) {
    if (ctx == nullptr || request == nullptr || request->data == nullptr) {
        return (ProtocolHandlerResult_t) {
            .status = PROTOCOL_HANDLER_ERR_NULL,
            .op = PROTOCOL_OP_WRITE,
            .source = HANDLER_LOG_ID,
            .code = PROTOCOL_ERR_NULL, // Need to think about what exactly code should be
            .line = __LINE__
            // currently null ptr do not have specific union field
        };
    }

    const Bootloader_Ctx *c = ctx;

    auto const result = bootloader_write_app(
        c->flash,
        request->offset,
        request->data,
        request->len
    );

    if (result.status != FLASH_OK) {
        return (ProtocolHandlerResult_t) {
            .status = PROTOCOL_HANDLER_ERR_FAILED,
            .op = PROTOCOL_OP_WRITE,
            .source = FLASH_LOG_ID,
            .code = result.status,
            .line = __LINE__,
            .info.write.offset = request->offset,
            .info.write.len = request->len
        };
    }

    return (ProtocolHandlerResult_t) {0};
}

[[nodiscard]]
static ProtocolHandlerResult_t handler_validate(void *ctx) {
    if (ctx == nullptr) {
        return (ProtocolHandlerResult_t) {
            .status = PROTOCOL_HANDLER_ERR_NULL,
            .op = PROTOCOL_OP_VALIDATE,
            .source = HANDLER_LOG_ID,
            .code = PROTOCOL_ERR_NULL, // Need to think about what exactly code should be
            .line = __LINE__
            // currently null ptr do not have specific union field, but they should have it
        };
    }

    const Bootloader_Ctx *c = ctx;

    auto const status = image_validate(c->app_base, c->app_flash_size);

    if (status != IMAGE_OK) {
        return (ProtocolHandlerResult_t) {
            .status = PROTOCOL_HANDLER_ERR_FAILED,
            .op = PROTOCOL_OP_VALIDATE,
            .source = IMAGE_LOG_ID,
            .code = status,
            .line = __LINE__,
            .info.validate.actual_crc = 5u, // tmp
            .info.validate.expected_crc = 0u // tmp
            // TODO need the crc from the image_validate_result struct, will be built later
        };
    }

    return (ProtocolHandlerResult_t) {0};
}

[[nodiscard]]
static ProtocolHandlerResult_t handler_boot(void *ctx) {

    if (ctx == nullptr) {
        return (ProtocolHandlerResult_t) {
            .status = PROTOCOL_HANDLER_ERR_NULL,
            .op = PROTOCOL_OP_BOOT,
            .source = HANDLER_LOG_ID,
            .code = PROTOCOL_ERR_NULL, // Need to think about what exactly code should be
            .line = __LINE__
            // currently null ptr do not have specific union field, but they should have it
        };
    }

    const Bootloader_Ctx *c = ctx;

    Image_Entry entry;
    auto const status = image_get_entry(
        c->app_base,
        c->app_flash_size,
        &entry
    );

    if (status != IMAGE_OK) {
        return (ProtocolHandlerResult_t) {
            .status = PROTOCOL_HANDLER_ERR_FAILED,
            .op = PROTOCOL_OP_BOOT,
            .source = IMAGE_LOG_ID,
            .code = status,
            .line = __LINE__,
            .info.boot.sp = 5u, // tmp
            .info.boot.rv = 0u // tmp
            // TODO need the crc from the image_get_entry_result struct, will be built later
        };
    }

    if (c->before_boot.fn != nullptr) {
        c->before_boot.fn(c->before_boot.ctx);
    }

    bootloader_jump(entry);
}

HANDLER_STATUS bootloader_handlers_init(Bootloader_Ctx *ctx, Protocol_Handlers *out) {

    if (ctx == nullptr || ctx->flash == nullptr || out == nullptr) {
        return HANDLER_ERR_NULL;
    }

    out->ctx = ctx;
    out->erase_app = handler_erase;
    out->write_app = handler_write;
    out->validate = handler_validate;
    out->boot = handler_boot;

    return HANDLER_OK;
}