//
// Created by ateco on 28/11/2026.
//


#pragma once
#include <stdint.h>
#define __IO volatile

/* Bit definitions the fault module uses. Copied by hand from ARM core_cm4.h,
   same names; the tests use independent literals to check them. */
#define SCB_ICSR_VECTACTIVE_Msk   (0x1FFUL)

#define SCB_CFSR_IACCVIOL_Msk     (1UL << 0)
#define SCB_CFSR_DACCVIOL_Msk     (1UL << 1)
#define SCB_CFSR_MMARVALID_Msk    (1UL << 7)
#define SCB_CFSR_IBUSERR_Msk      (1UL << 8)
#define SCB_CFSR_PRECISERR_Msk    (1UL << 9)
#define SCB_CFSR_IMPRECISERR_Msk  (1UL << 10)
#define SCB_CFSR_BFARVALID_Msk    (1UL << 15)
#define SCB_CFSR_UNDEFINSTR_Msk   (1UL << 16)
#define SCB_CFSR_INVSTATE_Msk     (1UL << 17)
#define SCB_CFSR_INVPC_Msk        (1UL << 18)
#define SCB_CFSR_NOCP_Msk         (1UL << 19)
#define SCB_CFSR_UNALIGNED_Msk    (1UL << 24)
#define SCB_CFSR_DIVBYZERO_Msk    (1UL << 25)

#define SCB_HFSR_VECTTBL_Msk      (1UL << 1)
#define SCB_HFSR_FORCED_Msk       (1UL << 30)

/* SysTick, same layout and names as ARM core_cm4.h */
typedef struct {
    __IO uint32_t CTRL;
    __IO uint32_t LOAD;
    __IO uint32_t VAL;
    __IO uint32_t CALIB;
} SysTick_Type;

#define SysTick_CTRL_ENABLE_Msk     (1UL << 0)
#define SysTick_CTRL_TICKINT_Msk    (1UL << 1)
#define SysTick_CTRL_CLKSOURCE_Msk  (1UL << 2)
#define SysTick_LOAD_RELOAD_Msk     (0xFFFFFFUL)

/* The NVIC calls the board makes. The host has no NVIC: a test that reaches them defines them. */
void NVIC_EnableIRQ(IRQn_Type IRQn);
void NVIC_DisableIRQ(IRQn_Type IRQn);
void NVIC_ClearPendingIRQ(IRQn_Type IRQn);

/* The core peripheral the board starts. Only its address is ever used on the host. */
#define SysTick ((SysTick_Type *)0xE000E010UL)
