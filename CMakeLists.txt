cmake_minimum_required(VERSION 3.20)
project(blink C)

set(CMAKE_C_STANDARD 23)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

add_library(mcu INTERFACE)

target_compile_options(mcu INTERFACE
        -mcpu=cortex-m4 -mthumb -ffreestanding -fno-tree-loop-distribute-patterns
        -Wall -Wextra -Wswitch-enum -Wconversion -Wshadow)

target_link_options(mcu INTERFACE
        -mcpu=cortex-m4 -mthumb
        -nostdlib -nostartfiles
)

add_subdirectory(third_party)
add_subdirectory(logger)
add_subdirectory(common)
add_subdirectory(drivers/fault)
add_subdirectory(drivers/regs)
add_subdirectory(drivers/flash)
add_subdirectory(drivers/rcc)
add_subdirectory(drivers/systick)
add_subdirectory(drivers/dma)
add_subdirectory(drivers/pwm)
add_subdirectory(drivers/gpio)
add_subdirectory(drivers/uart)
add_subdirectory(drivers/uart_dma)
add_subdirectory(drivers/dma_ring)
add_subdirectory(drivers/adc)
add_subdirectory(drivers/adc_dma)
add_subdirectory(drivers/timer_trigger)
add_subdirectory(serial)
add_subdirectory(drivers/i2c)
add_subdirectory(drivers/mpu6050)
add_subdirectory(drivers/servo)

add_subdirectory(board)
add_subdirectory(app)

add_subdirectory(boot)

add_executable(firmware startup.c main.c app_image_header.c)
target_link_libraries(firmware PRIVATE mcu logger common fault board dma flash pwm gpio rcc systick uart serial i2c mpu6050 servo app adc_monitor mic boot)

target_link_options(firmware PRIVATE
        -T${CMAKE_CURRENT_SOURCE_DIR}/f446.ld
        -Wl,-Map=${CMAKE_BINARY_DIR}/firmware.map)

set_target_properties(firmware PROPERTIES
        SUFFIX ".elf"
        LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/f446.ld)

add_subdirectory(bootloader)

add_custom_command(TARGET firmware POST_BUILD
    COMMAND arm-none-eabi-size $<TARGET_FILE:firmware>
)

add_custom_command(TARGET firmware POST_BUILD
    COMMAND python3 ${CMAKE_SOURCE_DIR}/tools/patch_image.py
        $<TARGET_FILE:firmware> ${CMAKE_BINARY_DIR}/firmware.bin
)

add_custom_target(flash_firmware
        COMMAND probe-rs download --chip STM32F446RETx --verify $<TARGET_FILE:firmware>
        COMMAND probe-rs reset --chip STM32F446RETx
        DEPENDS firmware
)