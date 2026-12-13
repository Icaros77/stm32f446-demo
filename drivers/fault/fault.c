//
// Created by ateco on 29/11/2026.
//

#include "fault.h"

#include <stddef.h>

#include "stm32f4xx.h"

// One row per cause bit of CFSR, in bit order: the lowest set bit wins.
//
// addr_valid is the *VALID bit that says "the fault address register holds the
// address of this fault". It only exists for the data faults (DACCVIOL ->
// MMARVALID, PRECISERR -> BFARVALID); for every other cause it is 0 and the
// text never gets the ", valid addr" suffix, even if the flag happens to be set.
typedef struct {
    uint32_t mask;
    uint32_t addr_valid;
    const char *text;
    const char *text_with_addr;
} cause_row_t;

static const cause_row_t cfsr_causes[] = {
    {SCB_CFSR_IACCVIOL_Msk,   0,                       "instruction access violation", nullptr},
    {SCB_CFSR_DACCVIOL_Msk,   SCB_CFSR_MMARVALID_Msk,  "data access violation",        "data access violation, valid addr"},
    {SCB_CFSR_IBUSERR_Msk,    0,                       "instruction bus error",        nullptr},
    {SCB_CFSR_PRECISERR_Msk,  SCB_CFSR_BFARVALID_Msk,  "precise data bus error",       "precise data bus error, valid addr"},
    {SCB_CFSR_IMPRECISERR_Msk, 0,                      "imprecise data bus error",     nullptr},
    {SCB_CFSR_UNDEFINSTR_Msk, 0,                       "undefined instruction",        nullptr},
    {SCB_CFSR_INVSTATE_Msk,   0,                       "invalid state",                nullptr},
    {SCB_CFSR_INVPC_Msk,      0,                       "invalid PC load",              nullptr},
    {SCB_CFSR_NOCP_Msk,       0,                       "no coprocessor",               nullptr},
    {SCB_CFSR_UNALIGNED_Msk,  0,                       "unaligned access",             nullptr},
    {SCB_CFSR_DIVBYZERO_Msk,  0,                       "divide by zero",               nullptr},
};

const char *fault_cause(uint32_t cfsr, uint32_t hfsr) {

    for (size_t i = 0; i < sizeof cfsr_causes / sizeof cfsr_causes[0]; i++) {
        const cause_row_t *row = &cfsr_causes[i];

        if (cfsr & row->mask) {
            if (row->addr_valid != 0 && (cfsr & row->addr_valid)) {
                return row->text_with_addr;
            }
            return row->text;
        }
    }

    // no cause bit in CFSR: look at what is left
    if (hfsr & SCB_HFSR_VECTTBL_Msk) {
        return "vector table read error";
    }

    if (cfsr != 0) {
        return "unknown fault status";      // only *VALID flags or reserved bits
    }

    if (hfsr & SCB_HFSR_FORCED_Msk) {
        return "forced hard fault, no status";
    }

    return "no fault flags";
}

// Which handler is running, from the exception number in ICSR.
static const char *handler_name(uint32_t icsr) {
    switch (icsr & SCB_ICSR_VECTACTIVE_Msk) {
        case 3:  return "hard_fault_handler";
        case 4:  return "mem_manage_handler";
        case 5:  return "bus_fault_handler";
        case 6:  return "usage_fault_handler";
        default: return "N/A";
    }
}

void fault_capture(
    ErrorFrame *frame_out,
    ErrorFrameStatus *frame_status_out,
    const uint32_t *frame,
    uint32_t cfsr,
    uint32_t hfsr,
    uint32_t mmfar,
    uint32_t bfar,
    uint32_t icsr
) {

    frame_out->r0 = frame[0];
    frame_out->r1 = frame[1];
    frame_out->r2 = frame[2];
    frame_out->r3 = frame[3];
    frame_out->r12 = frame[4];
    frame_out->lr = frame[5];
    frame_out->pc = frame[6];
    frame_out->xpsr = frame[7];

    frame_status_out->cfsr = cfsr;
    frame_status_out->hfsr = hfsr;

    if (cfsr & SCB_CFSR_BFARVALID_Msk) {
        frame_status_out->bfar = bfar;
    }

    if (cfsr & SCB_CFSR_MMARVALID_Msk) {
        frame_status_out->mmfar = mmfar;
    }

    frame_status_out->icsr = icsr & SCB_ICSR_VECTACTIVE_Msk;

    const char *name = handler_name(icsr);

    for (uint32_t i = 0; i < 31; i++) {
        frame_status_out->err_handler[i] = name[i];

        if (name[i] == '\0') {
            break;
        }

    }

    frame_status_out->err_handler[31] = '\0';
}
