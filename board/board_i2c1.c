//
// Created by ateco on 12/12/2026.
//

#include "board_i2c1.h"
#include "board_internal.h"
#include "gpio.h"

#include <stdatomic.h>

// static storage is a clear flag: nobody has taken I2C1 yet
static atomic_flag taken;

Board_Result_t board_i2c1_init(I2c_t *out, const RCC_Clocks *clocks, const I2C_Config *config) {

    if (out == nullptr || clocks == nullptr || config == nullptr) {
        return RESULT_FAILED(BOARD_ERR_I2C1, 0u);
    }

    if (atomic_flag_test_and_set(&taken)) {
        return RESULT_FAILED(BOARD_ERR_TAKEN, BOARD_I2C1);
    }

    rcc_enable_gpiob(RCC);

    gpio_set_alternate(GPIOB, 8u, 4u);
    gpio_set_alternate(GPIOB, 9u, 4u);

    gpio_set_output_type(GPIOB, 8u, GPIO_OTYPE_OPEN_DRAIN);
    gpio_set_output_type(GPIOB, 9u, GPIO_OTYPE_OPEN_DRAIN);

    gpio_set_pull(GPIOB, 8u, GPIO_PULL_UP);
    gpio_set_pull(GPIOB, 9u, GPIO_PULL_UP);

    gpio_set_speed(GPIOB, 8u, GPIO_SPEED_HIGH);
    gpio_set_speed(GPIOB, 9u, GPIO_SPEED_HIGH);

    rcc_enable_i2c1(RCC);

    auto const i2c_status = i2c_init(out, I2C1, config, clocks->apb1_hz);

    if (i2c_status != I2C_OK) {
        atomic_flag_clear(&taken);
        return RESULT_FAILED(BOARD_ERR_I2C1, i2c_status);
    }

    return RESULT_OK();
}

void board_i2c1_release(void) {
    atomic_flag_clear(&taken);
}
