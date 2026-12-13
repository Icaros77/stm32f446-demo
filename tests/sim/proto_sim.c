// A bootloader on the host: the real protocol.c and the real image validation, a fake flash
// (RAM) and a pseudo-terminal instead of the UART. tools/upload.py talks to it exactly as it
// talks to the board.
//
//   proto_sim <dump-file>
//
// Prints the path of its pseudo-terminal on the first line of stdout. When the host sends
// BOOT (after a good FINISH) it writes the flash image to <dump-file> and exits.

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "flash.h"
#include "protocol.h"
#include "image.h"
#include "log_source.h"
#include "pty.h"

#define ERASE_DELAY_US 300000   // the real erase stalls for seconds, the reply comes after

static uint8_t flash_image[APP_FLASH_SIZE];
static int master_fd = -1;
static const char *dump_path;
static long flip_at = -1;      // PROTO_SIM_FLIP_BYTE=N: corrupt the N-th received byte, once
static long received;

// ---- transport: the pty ----

static Transport_Result_t sim_read(void *ctx, uint8_t *buf, size_t len) {
    (void)ctx;
    struct pollfd p = { .fd = master_fd, .events = POLLIN };
    if (poll(&p, 1, 0) <= 0) {
        return (Transport_Result_t){ .bytes_count = 0u, .status = TRANSPORT_OK };
    }
    const ssize_t n = read(master_fd, buf, len);
    if (n < 0) {
        return (Transport_Result_t){ .bytes_count = 0u, .status = TRANSPORT_OK };   // EIO: no client yet
    }
    for (ssize_t i = 0; i < n; i++) {
        if (received++ == flip_at) {
            buf[i] ^= 0x01u;
        }
    }
    return (Transport_Result_t){ .bytes_count = (uint32_t)n, .status = TRANSPORT_OK };
}

static Transport_Result_t sim_write(void *ctx, const uint8_t *data, size_t len) {
    (void)ctx;
    const ssize_t n = write(master_fd, data, len);
    return (Transport_Result_t){ .bytes_count = n < 0 ? 0u : (uint32_t)n, .status = TRANSPORT_OK };
}

static Transport_Result_t sim_reset(void *ctx) {
    (void)ctx;
    uint8_t scratch[256];
    while (sim_read(nullptr, scratch, sizeof scratch).bytes_count > 0u) {}
    return (Transport_Result_t){ .bytes_count = 0u, .status = TRANSPORT_OK };
}

// ---- handlers: fake flash ----

static ProtocolHandlerResult_t sim_failure(
    const PROTOCOL_OP op, const uint32_t source, const uint32_t code
) {
    return (ProtocolHandlerResult_t) {
        .status = PROTOCOL_HANDLER_ERR_FAILED, .op = op, .source = source, .code = code
    };
}

static ProtocolHandlerResult_t sim_erase(void *ctx) {
    (void)ctx;
    usleep(ERASE_DELAY_US);
    memset(flash_image, 0xFF, sizeof flash_image);
    return (ProtocolHandlerResult_t){0};
}

static ProtocolHandlerResult_t sim_write_app(void *ctx, const ProtocolWriteRequest *request) {
    (void)ctx;
    if (request->offset % 4u != 0u || request->len % 4u != 0u) {
        return sim_failure(PROTOCOL_OP_WRITE, FLASH_LOG_ID, FLASH_ERR_ALIGN);
    }
    if (request->offset > APP_FLASH_SIZE || request->len > APP_FLASH_SIZE - request->offset) {
        return sim_failure(PROTOCOL_OP_WRITE, FLASH_LOG_ID, FLASH_ERR_RANGE);
    }
    memcpy(&flash_image[request->offset], request->data, request->len);
    return (ProtocolHandlerResult_t){0};
}

static ProtocolHandlerResult_t sim_validate(void *ctx) {
    (void)ctx;
    auto const status = image_validate(flash_image, sizeof flash_image);

    if (status != IMAGE_OK) {
        return sim_failure(PROTOCOL_OP_VALIDATE, IMAGE_LOG_ID, status);
    }
    return (ProtocolHandlerResult_t){0};
}

static ProtocolHandlerResult_t sim_boot(void *ctx) {
    (void)ctx;
    Image_Entry entry;
    auto const status = image_get_entry(flash_image, sizeof flash_image, &entry);
    if (status != IMAGE_OK) {
        return sim_failure(PROTOCOL_OP_BOOT, IMAGE_LOG_ID, status);
    }
    FILE *f = fopen(dump_path, "wb");
    if (f != nullptr) {
        fwrite(flash_image, 1u, sizeof flash_image, f);
        fclose(f);
    }
    exit(0);
}

static uint32_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)((uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u);
}

int main(int argc, char **argv) {
    if (argc != 2) {
        fprintf(stderr, "usage: proto_sim <dump-file>\n");
        return 2;
    }
    dump_path = argv[1];
    // Not 0xFF: a missing erase must show up as old data left in the flash.
    memset(flash_image, 0x00, sizeof flash_image);
    if (getenv("PROTO_SIM_FLIP_BYTE") != nullptr) {
        flip_at = atol(getenv("PROTO_SIM_FLIP_BYTE"));
    }

    const char *slave_path = nullptr;
    master_fd = pty_open_raw(&slave_path);
    if (master_fd < 0) {
        perror("pty");
        return 1;
    }

    printf("%s\n", slave_path);
    fflush(stdout);

    static Transport_t transport;
    transport.ctx = nullptr;
    transport.read = sim_read;
    transport.write = sim_write;
    transport.reset = sim_reset;

    static Protocol_Handlers handlers;
    handlers.ctx = nullptr;
    handlers.erase_app = sim_erase;
    handlers.write_app = sim_write_app;
    handlers.validate = sim_validate;
    handlers.boot = sim_boot;

    static Protocol_t protocol;
    if (protocol_init(&transport, &handlers, &protocol) != PROTOCOL_OK) {
        fprintf(stderr, "protocol_init failed\n");
        return 1;
    }

    for (;;) {
        // the simulator does not log: what the protocol reports is dropped here
        ProtocolPollEventResult_t event = protocol_poll(&protocol, now_ms());
        (void)event;
        usleep(100);
    }
}
