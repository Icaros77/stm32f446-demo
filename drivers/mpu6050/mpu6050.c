//
// Created by ateco on 02/12/2026.
//

#include "mpu6050.h"

#include <stddef.h>

[[nodiscard]]
MPU6050_STATUS mpu6050_init(
    Mpu6050_t *device,
    I2c_t *bus,
    const Mpu6050_Config *config
) {

    if (
        device == nullptr
        || bus == nullptr
        || bus->inner == nullptr
        || config == nullptr
    ) {
        return MPU6050_ERR_ARG;
    }

    if (config->addr > 0x7F) {
        return MPU6050_ERR_ARG;
    }

    switch (config->accel_range) {
        case MPU6050_RANGE_2G:
        case MPU6050_RANGE_4G:
        case MPU6050_RANGE_8G:
        case MPU6050_RANGE_16G: break;
        default: return MPU6050_ERR_ARG;
    };

    uint8_t check = 0x00;
    I2C_STATUS status = i2c_read_regs(bus, config->addr, MPU6050_WHO_AM_I, &check, 1);

    if (status != I2C_OK) {
        return MPU6050_ERR_I2C;
    }

    if (check != MPU6050_WHO_AM_I_VALUE) {
        return MPU6050_ERR_BAD_ID;
    }

    uint8_t pwr_up = 0x00;
    status = i2c_write_reg(bus, config->addr, MPU6050_PWR_MGMT_1, &pwr_up, 1);

    if (status != I2C_OK) {
        return MPU6050_ERR_I2C;
    }

    uint8_t accel_cfg = (uint8_t)(config->accel_range << 3);
    status = i2c_write_reg(bus, config->addr, MPU6050_ACCEL_CONFIG, &accel_cfg, 1);

    if (status != I2C_OK) {
        return MPU6050_ERR_I2C;
    }

    device->bus = bus;
    device->addr = config->addr;
    device->lsb_per_g = MPU6050_LSB_PER_G_2G >> config->accel_range;

    return MPU6050_OK;
}

[[nodiscard]]
MPU6050_STATUS mpu6050_read_accel_raw(Mpu6050_t *device, Mpu6050_AccelRaw *out) {

    if (device == nullptr || device->bus == nullptr || out == nullptr) {
        return MPU6050_ERR_ARG;
    }

    uint8_t values[6];

    const I2C_STATUS status = i2c_read_regs(
        device->bus,
        device->addr,
        MPU6050_ACCEL_REG,
        values,
        6
    );

    if (status != I2C_OK) {
        return MPU6050_ERR_I2C;
    }

    int16_t accel_x = (int16_t)((values[0] << 8) | values[1]);
    int16_t accel_y = (int16_t)((values[2] << 8) | values[3]);
    int16_t accel_z = (int16_t)((values[4] << 8) | values[5]);

    out->x = accel_x;
    out->y = accel_y;
    out->z = accel_z;

    return MPU6050_OK;
}

[[nodiscard]]
MPU6050_STATUS mpu6050_read_accel_mg(Mpu6050_t *device, Mpu6050_AccelMg *out) {

    if (device == nullptr || device->bus == nullptr || out == nullptr) {
        return MPU6050_ERR_ARG;
    }

    Mpu6050_AccelRaw accel_raw = {0};
    MPU6050_STATUS status = mpu6050_read_accel_raw(device, &accel_raw);

    if (status != MPU6050_OK) {
        return status;
    }

    int32_t mg_accel_x = (int32_t)(accel_raw.x * 1000) / device->lsb_per_g;
    int32_t mg_accel_y = (int32_t)(accel_raw.y * 1000) / device->lsb_per_g;
    int32_t mg_accel_z = (int32_t)(accel_raw.z * 1000) / device->lsb_per_g;

    out->x_mg = mg_accel_x;
    out->y_mg = mg_accel_y;
    out->z_mg = mg_accel_z;

    return MPU6050_OK;
}