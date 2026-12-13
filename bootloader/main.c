//
// Created by ateco on 05/12/2026.
//

#include <stdint.h>
#include <stdbool.h>

#include "board_button.h"
#include "board_fail.h"
#include "board_usart2.h"
#include "serial.h"
#include "rcc.h"
#include "image.h"
#include "systick.h"
#include "bootloader.h"
#include "flash.h"
#include "handlers.h"
#include "serial_transport.h"


#define FLASH_TOTAL_SIZE (512u * 1024u)
#define UART_FLUSH_WAIT 20000000u   // polls per wait; a full 256 byte ring needs about 22 ms at 115200

static Uart_t usart2;
static uint8_t rx_storage[256];
static uint8_t tx_storage[256];
static Serial_t serial2;
static Flash_t flash;
static Bootloader_Ctx bootloader_ctx;
static Transport_t transport;
static Protocol_Handlers handlers;

// What the LED blinks when the bootloader cannot start: one code per step.
enum {
    FAIL_CLOCK = 1,
    FAIL_SYSTICK,
    FAIL_USART2,
    FAIL_SERIAL,
    FAIL_BUTTON,
    FAIL_FLASH,
    FAIL_TRANSPORT,
    FAIL_HANDLERS,
    FAIL_PROTOCOL,
};

// The app must find USART2 the way the chip left it after reset, and must not get a USART2
// interrupt of ours. The last bytes of a reply may still be on the wire, so those go first.
// A stuck line must not keep the app from starting: after the timeouts we shut down anyway.
static void uart_shutdown_before_boot(void *ctx) {
    auto const serial = (Serial_t *)ctx;

    (void)serial_flush(serial, UART_FLUSH_WAIT);

    NVIC_DisableIRQ(USART2_IRQn);
    uart_reset(serial->uart);
    NVIC_ClearPendingIRQ(USART2_IRQn);
}

static void report_poll_event(const ProtocolPollEventResult_t *result) {
    (void)result;


}

[[noreturn]]
int main(void) {

    RCC_Clocks clocks;

    // the bootloader stays on the clock the chip starts with, so no board_clock_init here
    if (!rcc_clocks_read(RCC, 0u, &clocks)) {
        board_fail(FAIL_CLOCK);
    }

    if (systick_init(SysTick, clocks.hclk_hz) != SYSTICK_OK) {
        board_fail(FAIL_SYSTICK);
    }

    if (board_usart2_init(&usart2, &clocks, 115200u).status != BOARD_OK) {
        board_fail(FAIL_USART2);
    }

    auto const serial_result = serial_init(
        &serial2, &usart2, rx_storage, sizeof rx_storage, tx_storage, sizeof tx_storage
    );

    if (serial_result.status != SERIAL_OK) {
        board_fail(FAIL_SERIAL);
    }

    if (board_button_init().status != BOARD_OK) {
        board_fail(FAIL_BUTTON);
    }

    // Later we are going to remove this in favor of using the display to select the option

    if (!board_button_pressed()) {
        Image_Entry entry;
        auto const image_status = image_get_entry(
            (const uint8_t *)APP_FLASH_BASE,
            APP_FLASH_SIZE,
            &entry
        );

        if (image_status == IMAGE_OK) {
            uart_shutdown_before_boot(&serial2);
            bootloader_jump(entry);
        }
    }

    // The flash driver addresses flash by offset from FLASH_BASE, so it gets the whole 512K.
    // Which part may be touched is decided by app_flash.c, not here.
    const Flash_Config flash_config = {
        .memory = (volatile uint32_t *)FLASH_BASE,
        .size = FLASH_TOTAL_SIZE,
    };

    if (flash_init(FLASH, flash_config, &flash) != FLASH_OK) {
        board_fail(FAIL_FLASH);
    }

    if (serial_transport_init(&serial2, &transport) != SERIAL_TRANSPORT_OK) {
        board_fail(FAIL_TRANSPORT);
    }

    bootloader_ctx.flash = &flash;
    bootloader_ctx.app_base = (const uint8_t *)APP_FLASH_BASE;
    bootloader_ctx.app_flash_size = (size_t)APP_FLASH_SIZE;
    bootloader_ctx.before_boot = (Hook_t) {.fn = uart_shutdown_before_boot, .ctx = &serial2};

    if (bootloader_handlers_init(&bootloader_ctx, &handlers) != HANDLER_OK) {
        board_fail(FAIL_HANDLERS);
    }

    Protocol_t protocol;
    auto const proto_status = protocol_init(&transport, &handlers, &protocol);

    if (proto_status != PROTOCOL_OK) {
        board_fail(FAIL_PROTOCOL);
    }

    for (;;) {
        auto const result = protocol_poll(&protocol, systick_get_ticks());

        switch (result.status) {
            case PROTOCOL_EVENT_IDLE: continue;
            case PROTOCOL_EVENT_ERR_NULL:
            case PROTOCOL_EVENT_ERR_FRAME:
            case PROTOCOL_EVENT_HANDLER_FAILED: report_poll_event(&result); // tmp
        }
    }
}

void USART2_IRQHandler(void) {
    serial_irq(&serial2);
}
