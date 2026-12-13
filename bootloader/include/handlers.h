//
// Created by ateco on 08/12/2026.
//

#ifndef BLINK_HANDLERS_H
#define BLINK_HANDLERS_H

#include "flash.h"
#include "protocol.h"

typedef enum : uint8_t {
    HANDLER_OK = 0u,
    HANDLER_ERR_NULL
} HANDLER_STATUS;

typedef struct {
    void (*fn)(void *ctx);
    void *ctx;
} Hook_t;


typedef struct {
    const Flash_t *flash;
    const uint8_t *app_base;
    size_t app_flash_size;
    Hook_t before_boot;
} Bootloader_Ctx;

[[nodiscard]]
HANDLER_STATUS bootloader_handlers_init(Bootloader_Ctx *ctx, Protocol_Handlers *out);

#endif //BLINK_HANDLERS_H
