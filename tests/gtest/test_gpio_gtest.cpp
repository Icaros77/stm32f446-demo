//
// Created by ateco on 25/11/2026.
//


#include <gtest/gtest.h>
#include <cstdlib>

extern "C" {
#include "regs.h"
#include "rcc.h"
#include "gpio.h"

void assert_failed(const char *file, int line) {
    std::fprintf(stderr, "ASSERT failed at %s:%d\n", file, line);
    std::abort();
}
}

class RccTest : public ::testing::Test {
    protected:
        RCC_TypeDef rcc{};
        FLASH_TypeDef flash{};
        PWR_TypeDef pwr{};
};


TEST_F(RccTest, FailsWhenOverdriveNotReady) {
    auto result = rcc_clock_init_180mhz(&rcc, &flash, &pwr);
    EXPECT_EQ(result, RCC_PWR_CSR_ODRDY_NOT_READY);
}

TEST(Gpio, WriteOnUsesSetHalf) {
    GPIO_TypeDef fake {};
    gpio_write(&fake, 5, true);
    EXPECT_EQ(fake.BSRR, 1u << 5);
}
TEST(GpioDeathTest, Pin16Asserts) {
    GPIO_TypeDef fake{};
    EXPECT_DEATH(gpio_set_output(&fake, 16), "ASSERT failed") << "some message zes";
    EXPECT_DEATH(gpio_write(&fake, 16, true), "ASSERT failed");
}
