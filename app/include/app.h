//
// Created by ateco on 24/11/2026.
//

#ifndef BLINK_APP_H
#define BLINK_APP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "i2c.h"
#include "mpu6050.h"
#include "pwm.h"
#include "serial.h"
#include "servo.h"

// What the firmware does: read the MPU6050 every 50 ms, steer the servo with the x tilt,
// stream the readings over the serial port, echo what comes in. It gets its handles from main
// and knows nothing about pins, clocks or which board it runs on.

typedef enum : uint8_t {
    APP_OK = 0u,
    APP_ERR_NULL,
    APP_ERR_MPU6050,
    APP_ERR_SERVO,
} APP_STATUS;

typedef struct {
    Serial_t *serial;
    Mpu6050_t mpu6050;
    Servo_t servo;
    int16_t last_angle;         // the servo only moves when the angle changed enough
    uint32_t last_read_ms;
    uint32_t tx_dropped;        // bytes of the readings the transmit ring had no room for
} App_t;

// Brings up the MPU6050 and the servo on handles that are already initialised, and puts the
// servo at its start angle. `out` is only valid when the result is APP_OK.
[[nodiscard]]
APP_STATUS app_init(App_t *out, I2c_t *bus, Pwm_t *pwm, Serial_t *serial);

// One pass of the main loop. `now_ms` comes from the caller, so the 50 ms rhythm can be tested
// without a clock. A failed read or a failed servo move skips that round, the next one tries
// again. Returns true if a received byte was echoed.
[[nodiscard]]
bool app_step(App_t *app, uint32_t now_ms);

// ---- pure helpers, tested on their own ----

// Writes "ax=<mg> ay=<mg> az=<mg> \n" into buf (no NUL terminator).
// Returns the number of characters written, or 0 if an argument is NULL or the
// line does not fit in cap (buf contents are then unspecified).
[[nodiscard]]
size_t app_format_accel_line(
    const Mpu6050_AccelMg *accel,
    char *buf,
    size_t cap
);

// -1000..+1000 mg (a full 90 degree tilt) onto 0..180 degrees, clamped
[[nodiscard]]
uint16_t app_tilt_to_angle(int32_t mg);

#endif //BLINK_APP_H
