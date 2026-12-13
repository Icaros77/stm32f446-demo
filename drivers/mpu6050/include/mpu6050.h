//
// Created by ateco on 02/12/2026.
//

#ifndef BLINK_MPU6050_H
#define BLINK_MPU6050_H

#include <stdint.h>

#include "i2c.h"

typedef enum {
    MPU6050_RANGE_2G = 0u,
    MPU6050_RANGE_4G,
    MPU6050_RANGE_8G,
    MPU6050_RANGE_16G
} MPU6050_RANGE;

typedef struct {
    uint8_t addr;
    MPU6050_RANGE accel_range;
} Mpu6050_Config;

typedef enum {
    MPU6050_OK = 0,
    MPU6050_ERR_ARG,
    MPU6050_ERR_BAD_ID,
    MPU6050_ERR_I2C
} MPU6050_STATUS;

typedef struct {
    int16_t x, y, z;
} Mpu6050_AccelRaw;

typedef struct {
    int32_t x_mg, y_mg, z_mg;
} Mpu6050_AccelMg;

typedef struct {
    I2c_t *bus;
    uint8_t addr;
    int32_t lsb_per_g;
} Mpu6050_t;

[[nodiscard]]
MPU6050_STATUS mpu6050_init(
    Mpu6050_t *device,
    I2c_t *bus,
    const Mpu6050_Config *config
);

[[nodiscard]]
MPU6050_STATUS mpu6050_read_accel_raw(Mpu6050_t *device, Mpu6050_AccelRaw *out);

[[nodiscard]]
MPU6050_STATUS mpu6050_read_accel_mg(Mpu6050_t *device, Mpu6050_AccelMg *out);


#define MPU6050_WHO_AM_I 0x75
#define MPU6050_WHO_AM_I_VALUE 0x68
#define MPU6050_PWR_MGMT_1 0x6B
#define MPU6050_ACCEL_CONFIG 0x1C
#define MPU6050_ACCEL_REG 0x3B
#define MPU6050_LSB_PER_G_2G 16384

#define MPU6050_CONFIG(address, range) ((Mpu6050_Config) { \
    .addr = (address), \
    .accel_range = (range), \
})

#define MPU6050_CONFIG_0x68_RANGE_2G (MPU6050_CONFIG(0x68, MPU6050_RANGE_2G))

#endif //BLINK_MPU6050_H
