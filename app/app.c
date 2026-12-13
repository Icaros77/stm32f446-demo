//
// Created by ateco on 24/11/2026.
//
#include <stddef.h>
#include <stdbool.h>

#include "app.h"
#include "common.h"

constexpr uint32_t READ_PERIOD_MS = 50u;
constexpr int16_t START_ANGLE = 90;
constexpr int16_t ANGLE_DEADBAND = 3;      // smaller changes of the angle are not worth a servo move

APP_STATUS app_init(App_t *out, I2c_t *bus, Pwm_t *pwm, Serial_t *serial) {

    if (out == nullptr || bus == nullptr || pwm == nullptr || serial == nullptr) {
        return APP_ERR_NULL;
    }

    const Mpu6050_Config mpu_config = MPU6050_CONFIG_0x68_RANGE_2G;

    if (mpu6050_init(&out->mpu6050, bus, &mpu_config) != MPU6050_OK) {
        return APP_ERR_MPU6050;
    }

    const Servo_Config servo_config = SERVO_CONFIG_MG996R;

    if (servo_init(pwm, &servo_config, &out->servo) != SERVO_OK) {
        return APP_ERR_SERVO;
    }

    if (servo_set_angle(&out->servo, START_ANGLE) != SERVO_OK) {
        return APP_ERR_SERVO;
    }

    out->serial = serial;
    out->last_angle = START_ANGLE;
    out->last_read_ms = 0u;
    out->tx_dropped = 0u;

    return APP_OK;
}

// reads the accelerometer, moves the servo if the tilt changed enough, sends the reading
static void read_and_report(App_t *app) {

    Mpu6050_AccelMg accel = {0};

    if (mpu6050_read_accel_mg(&app->mpu6050, &accel) != MPU6050_OK) {
        return;
    }

    const int16_t angle = (int16_t)app_tilt_to_angle(accel.x_mg);

    if (angle - app->last_angle >= ANGLE_DEADBAND || app->last_angle - angle >= ANGLE_DEADBAND) {

        if (servo_set_angle(&app->servo, angle) != SERVO_OK) {
            return;
        }

        app->last_angle = angle;
    }

    char line[48];
    const size_t len = app_format_accel_line(&accel, line, sizeof line);

    app->tx_dropped += (uint32_t)(len - serial_write(app->serial, (const uint8_t *)line, len));
}

bool app_step(App_t *app, const uint32_t now_ms) {

    if (app == nullptr) {
        return false;
    }

    if (now_ms - app->last_read_ms >= READ_PERIOD_MS) {
        app->last_read_ms = now_ms;
        read_and_report(app);
    }

    uint8_t byte;

    if (serial_read(app->serial, &byte, 1u) != 1u) {
        return false;
    }

    (void)serial_write(app->serial, &byte, 1u);

    return true;
}

static bool append_axis(char *buf, size_t cap, size_t *pos, char axis, int32_t mg) {

    if (*pos + 3 > cap) {
        return false;
    }

    buf[(*pos)++] = 'a';
    buf[(*pos)++] = axis;
    buf[(*pos)++] = '=';

    const size_t written = common_format_i32(mg, &buf[*pos], cap - *pos);

    if (written == 0) {
        return false;
    }

    *pos += written;

    if (*pos >= cap) {
        return false;
    }

    buf[(*pos)++] = ' ';

    return true;
}

[[nodiscard]]
size_t app_format_accel_line(
    const Mpu6050_AccelMg *accel,
    char *buf,
    const size_t cap
) {

    if (accel == nullptr || buf == nullptr) {
        return 0u;
    }

    size_t pos = 0;

    if (!append_axis(buf, cap, &pos, 'x', accel->x_mg)
        || !append_axis(buf, cap, &pos, 'y', accel->y_mg)
        || !append_axis(buf, cap, &pos, 'z', accel->z_mg)) {
        return 0u;
    }

    if (pos >= cap) {
        return 0u;
    }

    buf[pos++] = '\n';

    return pos;
}


[[nodiscard]]
uint16_t app_tilt_to_angle(const int32_t mg) {

    const int32_t clamped = mg < -1000 ? -1000 : (mg > 1000 ? 1000 : mg);
    return (uint16_t)(((uint32_t)(clamped + 1000) * 180u) / 2000u);
}