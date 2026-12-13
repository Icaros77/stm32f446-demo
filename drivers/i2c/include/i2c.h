//
// Created by ateco on 30/11/2026.
//

#ifndef BLINK_I2C_H
#define BLINK_I2C_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#include "stm32f4xx.h"

typedef struct {
    uint32_t freq_mhz;
    uint32_t ccr;
    uint32_t trise;
    bool duty;
    bool fast_mode;
} I2C_Timing;

typedef struct {
    uint32_t scl_hz;
} I2C_Config;

typedef enum {
    I2C_TIMING_OK = 0,
    I2C_TIMING_NULL,
    I2C_TIMING_PCLK_NOT_WHOLE_MHZ,
    I2C_TIMING_PCLK_RANGE,
    I2C_TIMING_SCL_ZERO,
    I2C_TIMING_SCL_TOO_HIGH,
    I2C_TIMING_FAST_PCLK_TOO_LOW,
    I2C_TIMING_CCR_OVERFLOW
} I2C_TIMING_STATUS;

typedef enum {
    I2C_OK = 0,
    I2C_ERR_ARG,
    I2C_ERR_CONFIG,        // i2c_calc_timing rejected the clock or speed
    I2C_ERR_BUSY,          // BUSY stuck: something holds the bus (needs recovery)
    I2C_ERR_TIMEOUT,       // a flag (SB, ADDR, TXE, BTF, RXNE) never came
    I2C_ERR_NACK,          // AF: address or data not acknowledged
    I2C_ERR_BUS,           // BERR
    I2C_ERR_ARBITRATION,   // ARLO
} I2C_STATUS;

[[nodiscard]]
I2C_TIMING_STATUS i2c_calc_timing(
    uint32_t pclk_hz,
    const I2C_Config *config,
    I2C_Timing *out
);

typedef struct {
    I2C_TypeDef *inner;
} I2c_t;


[[nodiscard]]
I2C_STATUS i2c_init(
    I2c_t *bus,
    I2C_TypeDef *i2c,
    const I2C_Config *config,
    uint32_t pclk_hz
);

[[nodiscard]]
I2C_STATUS i2c_write_reg(
    I2c_t *bus,
    uint8_t addr,
    uint8_t reg,
    const uint8_t *data,
    size_t len
);

[[nodiscard]]
I2C_STATUS i2c_read_regs(
    I2c_t *bus,
    uint8_t addr,
    uint8_t reg,
    uint8_t *buf,
    size_t len
);

#define I2C1_CONFIG_400Kz_FAST_MODE ((I2C_Config){ \
    .scl_hz = 400000 \
})

#endif //BLINK_I2C_H
