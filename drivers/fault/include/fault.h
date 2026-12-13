//
// Created by ateco on 29/11/2026.
//

#ifndef BLINK_FAULT_H
#define BLINK_FAULT_H

#include <stdint.h>

typedef struct {
    uint32_t r0;
    uint32_t r1;
    uint32_t r2;
    uint32_t r3;
    uint32_t r12;
    uint32_t lr;
    uint32_t pc;
    uint32_t xpsr;
} ErrorFrame;

typedef struct {
    uint32_t cfsr;
    uint32_t hfsr;
    uint32_t bfar;
    uint32_t mmfar;
    uint32_t icsr;
    char err_handler[32];
} ErrorFrameStatus;

const char *fault_cause(uint32_t cfsr, uint32_t hfsr);
void fault_capture(
    ErrorFrame *frame_out,
    ErrorFrameStatus *frame_status_out,
    const uint32_t *frame,
    uint32_t cfsr,
    uint32_t hfsr,
    uint32_t mmfar,
    uint32_t bfar,
    uint32_t icsr
);

#endif //BLINK_FAULT_H
