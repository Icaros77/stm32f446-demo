//
// Created by ateco on 30/11/2026.
//

#include "i2c.h"

#include <stdint.h>
#include <stddef.h>

#include "common.h"
#include "stm32f4xx.h"



static I2C_STATUS i2c_fail(I2c_t *bus) {

    uint32_t sr = bus->inner->SR1;

    bus->inner->CR1 |= I2C_CR1_STOP_Msk;
    bus->inner->CR1 |= I2C_CR1_ACK_Msk;
    bus->inner->CR1 &= ~I2C_CR1_POS_Msk;

    bus->inner->SR1 &= ~(I2C_SR1_AF_Msk | I2C_SR1_BERR_Msk | I2C_SR1_ARLO_Msk);

    if ((sr & I2C_SR1_AF_Msk) == I2C_SR1_AF_Msk) {
        return I2C_ERR_NACK;
    }

    if ((sr & I2C_SR1_BERR_Msk) == I2C_SR1_BERR_Msk) {
        return I2C_ERR_BUS;
    }

    if ((sr & I2C_SR1_ARLO_Msk) == I2C_SR1_ARLO_Msk) {
        return I2C_ERR_ARBITRATION;
    }

    return I2C_ERR_TIMEOUT;
}


static I2C_STATUS read_1_byte(I2c_t *bus, uint8_t *buf) {

    // the NACK for the only byte must be armed BEFORE ADDR is cleared
    bus->inner->CR1 &= ~I2C_CR1_ACK_Msk;

    (void)bus->inner->SR1;
    (void)bus->inner->SR2;

    bus->inner->CR1 |= I2C_CR1_STOP_Msk;

    const bool result = common_wait_for(&bus->inner->SR1, I2C_SR1_RXNE_Msk, I2C_SR1_RXNE_Msk, 100'000);

    if (!result) {
        return i2c_fail(bus);
    }

    buf[0] = (uint8_t)bus->inner->DR;

    bus->inner->CR1 |= I2C_CR1_ACK_Msk;
    bus->inner->CR1 &= ~I2C_CR1_POS_Msk;

    return I2C_OK;
}

static I2C_STATUS read_2_bytes(I2c_t *bus, uint8_t *buf) {

    (void)bus->inner->SR1;
    (void)bus->inner->SR2;

    // ADDR is cleared: now switch the ACK off, the NACK goes to the second byte (POS)
    bus->inner->CR1 &= ~I2C_CR1_ACK_Msk;

    // BTF: byte 1 is in DR and byte 2 is in the shift register
    bool result = common_wait_for(&bus->inner->SR1, I2C_SR1_BTF_Msk, I2C_SR1_BTF_Msk, COMMON_WAIT_DEFAULT);

    if (!result) {
        return i2c_fail(bus);
    }

    buf[0] = (uint8_t)bus->inner->DR;

    bus->inner->CR1 |= I2C_CR1_STOP_Msk;

    // reading DR moved byte 2 from the shift register into DR
    result = common_wait_for(&bus->inner->SR1, I2C_SR1_RXNE_Msk, I2C_SR1_RXNE_Msk, COMMON_WAIT_DEFAULT);

    if (!result) {
        return i2c_fail(bus);
    }

    buf[1] = (uint8_t)bus->inner->DR;

    bus->inner->CR1 |= I2C_CR1_ACK_Msk;
    bus->inner->CR1 &= ~I2C_CR1_POS_Msk;

    return I2C_OK;
}

static I2C_STATUS read_n_bytes(I2c_t *bus, uint8_t *buf, size_t len) {

    (void)bus->inner->SR1;
    (void)bus->inner->SR2;

    bool result;

    for (size_t i = 0; i < len - 3; i++) {

        result  = common_wait_for(&bus->inner->SR1, I2C_SR1_RXNE_Msk, I2C_SR1_RXNE_Msk, COMMON_WAIT_DEFAULT);

        if (!result) {
            return i2c_fail(bus);
        }

        buf[i] = (uint8_t)bus->inner->DR;
    }

    result = common_wait_for(&bus->inner->SR1, I2C_SR1_BTF_Msk, I2C_SR1_BTF_Msk, COMMON_WAIT_DEFAULT);

    if (!result) {
        return i2c_fail(bus);
    }

    bus->inner->CR1 &= ~(I2C_CR1_ACK_Msk);

    buf[len - 3] = (uint8_t)bus->inner->DR;

    bus->inner->CR1 |= I2C_CR1_STOP_Msk;

    for (size_t i = len - 2; i < len; i++) {

        result = common_wait_for(&bus->inner->SR1, I2C_SR1_RXNE_Msk, I2C_SR1_RXNE_Msk, COMMON_WAIT_DEFAULT);

        if (!result) {
            return i2c_fail(bus);
        }

        buf[i] = (uint8_t)bus->inner->DR;
    }

    bus->inner->CR1 |= I2C_CR1_ACK_Msk;
    bus->inner->CR1 &= ~(I2C_CR1_POS_Msk);

    return I2C_OK;
}

I2C_TIMING_STATUS i2c_calc_timing(
    uint32_t pclk_hz,
    const I2C_Config *config,
    I2C_Timing *out
) {

    if (config == nullptr || out == nullptr) {
        return I2C_TIMING_NULL;
    }

    if (pclk_hz % 1000000u != 0) {
        return I2C_TIMING_PCLK_NOT_WHOLE_MHZ;
    }

    bool fast = config->scl_hz > 100000u;
    uint32_t mhz = pclk_hz / 1000000u;

    if (mhz < 2 || mhz > 50) {
        return I2C_TIMING_PCLK_RANGE;
    }

    if (config->scl_hz == 0) {
        return I2C_TIMING_SCL_ZERO;
    }

    if (config->scl_hz > 400000u) {
        return I2C_TIMING_SCL_TOO_HIGH;
    }

    if (fast && mhz < 4) {
        return I2C_TIMING_FAST_PCLK_TOO_LOW;
    }

    uint32_t div = (fast ? 3u : 2u) * config->scl_hz;

    uint32_t ccr = (pclk_hz + div - 1u) / div;
    if (ccr > 0xFFFu) {
        return I2C_TIMING_CCR_OVERFLOW;
    }

    uint32_t trise;
    uint32_t f_clk = pclk_hz / 1000000u;

    if (fast) {
        trise = f_clk * 300 / 1000 + 1;
    } else {
        trise = f_clk + 1;
    }

    out->ccr = ccr;
    out->freq_mhz = f_clk;
    out->trise = trise;
    out->fast_mode = fast;
    out->duty = false;

    return I2C_TIMING_OK;
}

[[nodiscard]]
I2C_STATUS i2c_init(
    I2c_t *bus,
    I2C_TypeDef *i2c,
    const I2C_Config *config,
    uint32_t pclk_hz
) {
    if (bus == nullptr || i2c == nullptr || config == nullptr) {
        return I2C_ERR_ARG;
    }

    I2C_Timing timing = {0};
    I2C_TIMING_STATUS result = i2c_calc_timing(pclk_hz, config, &timing);

    if (result != I2C_TIMING_OK) {
        return I2C_ERR_CONFIG;
    }

    i2c->CR1 &= ~(I2C_CR1_PE_Msk);

    i2c->CR2 &= ~I2C_CR2_FREQ_Msk;
    i2c->TRISE &= ~I2C_TRISE_TRISE_Msk;
    i2c->CCR &= ~(I2C_CCR_CCR_Msk | I2C_CCR_DUTY_Msk | I2C_CCR_FS_Msk);

    i2c->CR2 |= (timing.freq_mhz << I2C_CR2_FREQ_Pos);
    i2c->TRISE |= timing.trise << I2C_TRISE_TRISE_Pos;
    i2c->CCR |= (
        timing.ccr << I2C_CCR_CCR_Pos
        | (uint32_t) timing.duty << I2C_CCR_DUTY_Pos
        | (uint32_t) timing.fast_mode << I2C_CCR_FS_Pos
    );

    i2c->CR1 |= I2C_CR1_PE_Msk;

    bus->inner = i2c;

    return I2C_OK;
}


[[nodiscard]]
I2C_STATUS i2c_write_reg(
    I2c_t *bus,
    uint8_t addr,
    uint8_t reg,
    const uint8_t *data,
    size_t len
) {

    if (bus == nullptr || bus->inner == nullptr) {
        return I2C_ERR_ARG;
    }

    if (len > 0 && data == nullptr) {
        return I2C_ERR_ARG;
    }

    if (addr > 0x7F) {
        return I2C_ERR_ARG;
    }

    bool result = common_wait_for(&bus->inner->SR2, I2C_SR2_BUSY_Msk, 0, COMMON_WAIT_DEFAULT);

    if (!result) {
        return I2C_ERR_BUSY;
    }

    bus->inner->CR1 |= I2C_CR1_START_Msk;


    result = common_wait_for(&bus->inner->SR1, I2C_SR1_SB_Msk, I2C_SR1_SB_Msk, COMMON_WAIT_DEFAULT);

    if (!result) {
        return i2c_fail(bus);
    }

    bus->inner->DR = (uint32_t)addr << 1u; // W

    result = common_wait_for(&bus->inner->SR1, I2C_SR1_ADDR_Msk, I2C_SR1_ADDR_Msk, COMMON_WAIT_DEFAULT);

    if (!result) {
        return i2c_fail(bus);
    }

    (void)bus->inner->SR1;
    (void)bus->inner->SR2;

    bus->inner->DR = reg;

    result = common_wait_for(&bus->inner->SR1, I2C_SR1_TXE_Msk, I2C_SR1_TXE_Msk, COMMON_WAIT_DEFAULT);

    if (!result) {
        return i2c_fail(bus);
    }

    for (size_t i = 0; i < len; i++) {

        bus->inner->DR = data[i];

        result = common_wait_for(&bus->inner->SR1, I2C_SR1_TXE_Msk, I2C_SR1_TXE_Msk, COMMON_WAIT_DEFAULT);

        if (!result) {
            return i2c_fail(bus);
        }
    }

    result = common_wait_for(&bus->inner->SR1, I2C_SR1_BTF_Msk, I2C_SR1_BTF_Msk, COMMON_WAIT_DEFAULT);

    if (!result) {
        return i2c_fail(bus);
    }

    bus->inner->CR1 |= I2C_CR1_STOP_Msk;

    return I2C_OK;
}

[[nodiscard]]
I2C_STATUS i2c_read_regs(
    I2c_t *bus,
    uint8_t addr,
    uint8_t reg,
    uint8_t *buf,
    size_t len
) {

    if (bus == nullptr || bus->inner == nullptr || buf == nullptr) {
        return I2C_ERR_ARG;
    }

    if (len == 0) {
        return I2C_ERR_ARG;
    }

    if (addr > 0x7F) {
        return I2C_ERR_ARG;
    }

    bool result = common_wait_for(&bus->inner->SR2, I2C_SR2_BUSY_Msk, 0, COMMON_WAIT_DEFAULT);

    if (!result) {
        return I2C_ERR_BUSY;
    }

    bus->inner->CR1 |= I2C_CR1_START_Msk;

    result = common_wait_for(&bus->inner->SR1, I2C_SR1_SB_Msk, I2C_SR1_SB_Msk, COMMON_WAIT_DEFAULT);

    if (!result) {
        return i2c_fail(bus);
    }

    bus->inner->DR = addr << 1u;

    result = common_wait_for(&bus->inner->SR1, I2C_SR1_ADDR_Msk, I2C_SR1_ADDR_Msk, COMMON_WAIT_DEFAULT);

    if (!result) {
        return i2c_fail(bus);
    }

    (void)bus->inner->SR1;
    (void)bus->inner->SR2;

    bus->inner->DR = reg;

    result = common_wait_for(&bus->inner->SR1, I2C_SR1_TXE_Msk, I2C_SR1_TXE_Msk, COMMON_WAIT_DEFAULT);

    if (!result) {
        return i2c_fail(bus);
    }

    result = common_wait_for(&bus->inner->SR1, I2C_SR1_BTF_Msk, I2C_SR1_BTF_Msk, COMMON_WAIT_DEFAULT);

    if (!result) {
        return i2c_fail(bus);
    }

    // ACK on for every read. For exactly two bytes POS is set as well: it moves the
    // ACK/NACK decision one byte later, so the NACK lands on the second byte.
    bus->inner->CR1 |= I2C_CR1_ACK_Msk;

    if (len == 2) {
        bus->inner->CR1 |= I2C_CR1_POS_Msk;
    }

    bus->inner->CR1 |= I2C_CR1_START_Msk;

    result = common_wait_for(&bus->inner->SR1, I2C_SR1_SB_Msk, I2C_SR1_SB_Msk, COMMON_WAIT_DEFAULT);

    if (!result) {
        return i2c_fail(bus);
    }

    bus->inner->DR = (addr << 1u) | 1;

    result  = common_wait_for(&bus->inner->SR1, I2C_SR1_ADDR_Msk, I2C_SR1_ADDR_Msk, COMMON_WAIT_DEFAULT);

    if (!result) {
        return i2c_fail(bus);
    }

    switch (len) {
        case 1: return read_1_byte(bus, buf);
        case 2: return read_2_bytes(bus, buf);
        default: return read_n_bytes(bus, buf, len);
    }

}