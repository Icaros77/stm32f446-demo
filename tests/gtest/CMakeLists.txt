cmake_minimum_required(VERSION 3.20)
project(gtest_tests C CXX)
set(CMAKE_CXX_STANDARD 20)

find_package(GTest REQUIRED)
set(FW ../../01_blink)

add_executable(test_gpio_gtest test_gpio_gtest.cpp ${FW}/drivers/gpio/gpio.c ${FW}/drivers/rcc/rcc.c ${FW}/common/common.c)
target_include_directories(test_gpio_gtest PRIVATE
        ${FW}/drivers/gpio/include ${FW}/drivers/regs/include ${FW}/drivers/rcc/include ${FW}/common/include)
target_link_libraries(test_gpio_gtest PRIVATE GTest::gtest_main)

