cmake_minimum_required(VERSION 3.20)
project(firmware_tests C)

set(CMAKE_C_STANDARD 23)
set(CMAKE_C_STANDARD_REQUIRED ON)
enable_testing()

add_library(host_flags INTERFACE)
# undefined behaviour stops the test (the default is to print and go on, which no test notices)
target_compile_options(host_flags INTERFACE -Wall -Wextra -Wshadow -Wswitch-enum -Wconversion -g -fsanitize=address,undefined -fno-sanitize-recover=undefined)
target_link_options(host_flags INTERFACE -fsanitize=address,undefined -fno-sanitize-recover=undefined)

set(FW ${CMAKE_CURRENT_SOURCE_DIR}/..)

# ST's device headers on the host. Our own stub core_cm4.h (tests/stubs) must come
# BEFORE the real core headers, which are not on this path on purpose.
add_library(cmsis_host INTERFACE)
target_include_directories(cmsis_host BEFORE INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/stubs)
target_include_directories(cmsis_host SYSTEM INTERFACE ${FW}/third_party/cmsis-device-f4/Include)
target_compile_definitions(cmsis_host INTERFACE STM32F446xx)

include(FetchContent)
FetchContent_Declare(unity
        GIT_REPOSITORY https://github.com/ThrowTheSwitch/Unity.git
        GIT_TAG v2.6.0)
FetchContent_MakeAvailable(unity)
# lets a test main call UnityParseOptions(argc, argv): ./test_x -n <name> | -f <substring> | -l
target_compile_definitions(unity PUBLIC UNITY_USE_COMMAND_LINE_ARGS)
target_compile_options(unity PRIVATE -Wno-error=missing-declarations -Wno-missing-declarations)

find_package(cmocka REQUIRED)

function(add_unity_test name)
    cmake_parse_arguments(T "" "" "SOURCES;INCLUDES;WRAPS" ${ARGN})
    add_executable(test_${name} test_${name}.c ${T_SOURCES})
    target_include_directories(test_${name} PRIVATE ${T_INCLUDES})
    target_link_libraries(test_${name} PRIVATE host_flags cmsis_host unity)
    foreach(fn IN LISTS T_WRAPS)
        target_link_options(test_${name} PRIVATE -Wl,--wrap=${fn})
    endforeach()
    add_test(NAME ${name} COMMAND test_${name})
endfunction()

function(add_cmocka_test name)
    cmake_parse_arguments(T "" "" "SOURCES;INCLUDES;WRAPS" ${ARGN})
    add_executable(test_${name} test_${name}.c ${T_SOURCES})
    target_include_directories(test_${name} PRIVATE ${T_INCLUDES})
    target_link_libraries(test_${name} PRIVATE host_flags cmsis_host cmocka)
    foreach(fn IN LISTS T_WRAPS)
        target_link_options(test_${name} PRIVATE -Wl,--wrap=${fn})
    endforeach()
    add_test(NAME ${name} COMMAND test_${name})
endfunction()

function(add_fw_test name)
    cmake_parse_arguments(T "" "" "SOURCES;INCLUDES" ${ARGN})
    add_executable(test_${name} test_${name}.c ${T_SOURCES})
    target_include_directories(test_${name} PRIVATE . ${T_INCLUDES})
    target_link_libraries(test_${name} PRIVATE host_flags cmsis_host)
    add_test(NAME ${name} COMMAND test_${name})
endfunction()

add_unity_test(gpio
        SOURCES ${FW}/drivers/gpio/gpio.c
        INCLUDES ${FW}/drivers/gpio/include ${FW}/common/include
)

add_unity_test(board
        SOURCES ${FW}/board/board_clock.c ${FW}/board/board_led.c ${FW}/board/board_button.c ${FW}/board/board_usart2.c ${FW}/board/board_i2c1.c ${FW}/board/board_pwm.c ${FW}/board/board_dma.c ${FW}/board/board_dma1.c ${FW}/board/board_dma2.c ${FW}/board/board_usart2_dma.c ${FW}/board/board_adc.c ${FW}/board/board_adc1.c ${FW}/board/board_adc2_scan.c ${FW}/board/board_mco1.c ${FW}/board/board_fail.c ${FW}/drivers/pwm/pwm.c
        INCLUDES ${FW}/board/include ${FW}/board ${FW}/common/include ${FW}/drivers/rcc/include ${FW}/drivers/gpio/include
        ${FW}/drivers/uart/include ${FW}/drivers/i2c/include ${FW}/drivers/pwm/include ${FW}/drivers/systick/include
        ${FW}/drivers/dma/include ${FW}/drivers/uart_dma/include ${FW}/drivers/adc/include ${FW}/drivers/adc_dma/include ${FW}/drivers/timer_trigger/include
        WRAPS rcc_enable_gpioa rcc_enable_gpiob rcc_enable_gpioc rcc_enable_usart2 rcc_enable_i2c1 rcc_enable_tim2 rcc_mco1_enable rcc_clock_init systick_init gpio_set_output gpio_write gpio_set_alternate gpio_set_speed gpio_set_pull gpio_set_output_type gpio_is_set_low uart_init i2c_init pwm_init dma_init rcc_enable_dma1 rcc_enable_dma2 uart_dma_init rcc_enable_adc1 gpio_set_analog adc_common_init adc_init adc_sample_time rcc_enable_adc2 rcc_enable_tim8 adc_common_verify adc_sequence adc_scan_config timer_trigger_init adc_dma_init
)

add_unity_test(app
        SOURCES ${FW}/app/app.c ${FW}/serial/serial.c ${FW}/serial/serial_dma.c ${FW}/drivers/uart_dma/uart_dma.c ${FW}/drivers/dma_ring/dma_ring.c ${FW}/drivers/dma/dma.c ${FW}/drivers/uart/uart.c
        ${FW}/drivers/mpu6050/mpu6050.c ${FW}/drivers/pwm/pwm.c ${FW}/drivers/servo/servo.c
        ${FW}/common/ring_buffer.c ${FW}/common/common.c
        INCLUDES ${FW}/app/include ${FW}/common/include ${FW}/serial/include ${FW}/drivers/uart/include ${FW}/drivers/uart_dma/include ${FW}/drivers/dma_ring/include ${FW}/drivers/dma/include
        ${FW}/drivers/i2c/include ${FW}/drivers/mpu6050/include ${FW}/drivers/pwm/include ${FW}/drivers/servo/include
        WRAPS i2c_read_regs i2c_write_reg
)

add_unity_test(systick
        SOURCES ${FW}/drivers/systick/systick.c
        INCLUDES ${FW}/drivers/systick/include
)

add_unity_test(rcc
        SOURCES ${FW}/drivers/rcc/rcc.c ${FW}/common/common.c
        INCLUDES ${FW}/drivers/rcc/include ${FW}/common/include)

add_cmocka_test(rcc_waits
        SOURCES ${FW}/drivers/rcc/rcc.c
        INCLUDES ${FW}/drivers/rcc/include ${FW}/common/include
        WRAPS common_wait_for)

add_unity_test(fault
        SOURCES ${FW}/drivers/fault/fault.c
        INCLUDES ${FW}/drivers/fault/include
)

add_unity_test(uart
        SOURCES ${FW}/drivers/uart/uart.c ${FW}/common/common.c
        INCLUDES ${FW}/drivers/uart/include ${FW}/common/include
)

add_unity_test(serial
        SOURCES ${FW}/serial/serial.c ${FW}/serial/serial_dma.c ${FW}/drivers/uart_dma/uart_dma.c ${FW}/drivers/dma_ring/dma_ring.c ${FW}/drivers/dma/dma.c ${FW}/drivers/uart/uart.c ${FW}/common/common.c ${FW}/common/ring_buffer.c
        INCLUDES ${FW}/serial/include ${FW}/drivers/uart/include ${FW}/drivers/uart_dma/include ${FW}/drivers/dma_ring/include ${FW}/drivers/dma/include ${FW}/common/include
        WRAPS uart_irq_disable
)

# serial's DMA mode runs the real uart_dma, uart and dma drivers on fake registers; uart_dma_tx_start and
# ring_buffer_peek are wrapped to see which piece was handed to the stream and to play the writer in a race
add_unity_test(serial_dma
        SOURCES ${FW}/serial/serial.c ${FW}/serial/serial_dma.c ${FW}/drivers/uart_dma/uart_dma.c ${FW}/drivers/dma_ring/dma_ring.c ${FW}/drivers/dma/dma.c ${FW}/drivers/uart/uart.c ${FW}/common/common.c ${FW}/common/ring_buffer.c
        INCLUDES ${FW}/serial/include ${FW}/drivers/uart/include ${FW}/drivers/uart_dma/include ${FW}/drivers/dma_ring/include ${FW}/drivers/dma/include ${FW}/common/include
        WRAPS uart_dma_tx_start ring_buffer_peek dma_remaining
)

add_unity_test(serial_rx
        SOURCES ${FW}/serial/serial.c ${FW}/serial/serial_dma.c ${FW}/drivers/uart_dma/uart_dma.c ${FW}/drivers/dma_ring/dma_ring.c ${FW}/drivers/dma/dma.c ${FW}/drivers/uart/uart.c ${FW}/common/common.c ${FW}/common/ring_buffer.c
        INCLUDES ${FW}/serial/include ${FW}/drivers/uart/include ${FW}/drivers/uart_dma/include ${FW}/drivers/dma_ring/include ${FW}/drivers/dma/include ${FW}/common/include
)

add_unity_test(serial_tx
        SOURCES ${FW}/serial/serial.c ${FW}/serial/serial_dma.c ${FW}/drivers/uart_dma/uart_dma.c ${FW}/drivers/dma_ring/dma_ring.c ${FW}/drivers/dma/dma.c ${FW}/drivers/uart/uart.c ${FW}/common/common.c ${FW}/common/ring_buffer.c
        INCLUDES ${FW}/serial/include ${FW}/drivers/uart/include ${FW}/drivers/uart_dma/include ${FW}/drivers/dma_ring/include ${FW}/drivers/dma/include ${FW}/common/include
)

add_unity_test(rcc_clocks
        SOURCES ${FW}/drivers/rcc/rcc.c ${FW}/common/common.c
        INCLUDES ${FW}/drivers/rcc/include ${FW}/common/include)

add_unity_test(rcc_config
        SOURCES ${FW}/drivers/rcc/rcc.c ${FW}/common/common.c
        INCLUDES ${FW}/drivers/rcc/include ${FW}/common/include)

add_unity_test(rcc_init
        SOURCES ${FW}/drivers/rcc/rcc.c ${FW}/common/common.c
        INCLUDES ${FW}/drivers/rcc/include ${FW}/common/include)

add_unity_test(i2c_timing
        SOURCES ${FW}/drivers/i2c/i2c.c ${FW}/common/common.c
        INCLUDES ${FW}/drivers/i2c/include ${FW}/common/include
)

# The master tests replace common_wait_for with a scripted fake (see the test file).
add_unity_test(i2c_master
        SOURCES ${FW}/drivers/i2c/i2c.c
        INCLUDES ${FW}/drivers/i2c/include ${FW}/common/include
        WRAPS common_wait_for
)

# dma_stop waits for EN to read 0: common_wait_for is replaced by a scripted fake (see the test)
add_unity_test(dma
        SOURCES ${FW}/drivers/dma/dma.c
        INCLUDES ${FW}/drivers/dma/include ${FW}/common/include
        WRAPS common_wait_for
)

# uart_dma runs the real uart and dma drivers on fake registers; dma_start and common_wait_for are
# wrapped only to note what CR3 held at the moment (the order of start and stop is the point)
add_unity_test(uart_dma
        SOURCES ${FW}/drivers/uart_dma/uart_dma.c ${FW}/drivers/uart/uart.c ${FW}/drivers/dma/dma.c ${FW}/common/common.c
        INCLUDES ${FW}/drivers/uart_dma/include ${FW}/drivers/uart/include ${FW}/drivers/dma/include ${FW}/common/include
        WRAPS dma_start common_wait_for
)

# adc_dma runs the real adc and dma drivers on fake registers; dma_start, adc_trigger_arm and common_wait_for
# are wrapped only to note what CR2 held at the moment (the order of start and stop is the point)
add_unity_test(adc_dma
        SOURCES ${FW}/drivers/adc_dma/adc_dma.c ${FW}/drivers/adc/adc.c ${FW}/drivers/dma/dma.c ${FW}/common/common.c
        INCLUDES ${FW}/drivers/adc_dma/include ${FW}/drivers/adc/include ${FW}/drivers/dma/include ${FW}/common/include
        WRAPS dma_start adc_trigger_arm common_wait_for
)

add_unity_test(timer_trigger
        SOURCES ${FW}/drivers/timer_trigger/timer_trigger.c
        INCLUDES ${FW}/drivers/timer_trigger/include
)

# adc_convert waits for the end of the conversion: common_wait_for is replaced by a scripted fake (see the test)
add_unity_test(adc
        SOURCES ${FW}/drivers/adc/adc.c
        INCLUDES ${FW}/drivers/adc/include ${FW}/common/include
        WRAPS common_wait_for
)

add_unity_test(adc_units
        SOURCES ${FW}/drivers/adc/adc_units.c
        INCLUDES ${FW}/drivers/adc/include
)

# adc_monitor on the real adc_units; the adc itself (convert, the internal switches) is a scripted fake
add_unity_test(adc_monitor
        SOURCES ${FW}/app/adc_monitor.c ${FW}/drivers/adc/adc_units.c ${FW}/common/common.c
        INCLUDES ${FW}/app/include ${FW}/drivers/adc/include ${FW}/common/include
        WRAPS adc_convert adc_internal_select
)

# the level maths on a block of samples: pure arithmetic
add_unity_test(mic_level
        SOURCES ${FW}/app/mic_level.c
        INCLUDES ${FW}/app/include
)

# mic_report: the levels of many blocks held as one, and the line that is written (the headers of mic come along)
add_unity_test(mic_report
        SOURCES ${FW}/app/mic_report.c ${FW}/common/common.c
        INCLUDES ${FW}/app/include ${FW}/drivers/adc_dma/include ${FW}/drivers/adc/include ${FW}/drivers/timer_trigger/include
        ${FW}/drivers/dma_ring/include ${FW}/drivers/dma/include ${FW}/common/include
)

# mic on the real dma and dma_ring drivers and fake registers; the scan (adc_dma) and the timer are recorders,
# because what is tested is the order mic asks for things in
add_unity_test(mic
        SOURCES ${FW}/app/mic.c ${FW}/drivers/dma_ring/dma_ring.c ${FW}/drivers/dma/dma.c ${FW}/common/common.c
        INCLUDES ${FW}/app/include ${FW}/drivers/adc_dma/include ${FW}/drivers/adc/include ${FW}/drivers/timer_trigger/include
        ${FW}/drivers/dma_ring/include ${FW}/drivers/dma/include ${FW}/common/include
        WRAPS adc_dma_start adc_dma_stop adc_dma_overrun_seen timer_trigger_start timer_trigger_stop
)

# dma_ring on the real dma driver and fake registers; dma_remaining is wrapped to run a hook right after the position is read
add_unity_test(dma_ring
        SOURCES ${FW}/drivers/dma_ring/dma_ring.c ${FW}/drivers/dma/dma.c ${FW}/common/common.c
        INCLUDES ${FW}/drivers/dma_ring/include ${FW}/drivers/dma/include ${FW}/common/include
        WRAPS dma_remaining
)

add_unity_test(ring_buffer
        SOURCES ${FW}/common/ring_buffer.c
        INCLUDES ${FW}/common/include
)

add_unity_test(mpu6050
        SOURCES ${FW}/drivers/mpu6050/mpu6050.c
        INCLUDES ${FW}/drivers/mpu6050/include ${FW}/drivers/i2c/include
)

add_unity_test(common_format
        SOURCES ${FW}/common/common.c
        INCLUDES ${FW}/common/include
)

add_unity_test(pwm
    SOURCES ${FW}/drivers/pwm/pwm.c
    INCLUDES ${FW}/drivers/pwm/include
)

add_unity_test(servo
    SOURCES ${FW}/drivers/servo/servo.c
    INCLUDES ${FW}/drivers/servo/include ${FW}/drivers/pwm/include
)

add_unity_test(crc32
    SOURCES ${FW}/common/common.c
    INCLUDES ${FW}/common/include
)


add_unity_test(image
    SOURCES ${FW}/boot/boot.c ${FW}/common/common.c
    INCLUDES ${FW}/boot/include ${FW}/common/include
)


add_unity_test(flash
    SOURCES ${FW}/drivers/flash/flash.c ${FW}/common/common.c
    INCLUDES ${FW}/drivers/flash/include ${FW}/common/include
    WRAPS common_wait_for
)

add_unity_test(protocol
    SOURCES ${FW}/bootloader/protocol.c ${FW}/common/common.c
    INCLUDES ${FW}/bootloader/include ${FW}/boot/include ${FW}/drivers/flash/include ${FW}/common/include ${FW}/logger/include
)

add_unity_test(app_flash
    SOURCES ${FW}/bootloader/app_flash.c ${FW}/drivers/flash/flash.c ${FW}/common/common.c
    INCLUDES ${FW}/bootloader/include ${FW}/boot/include ${FW}/drivers/flash/include ${FW}/common/include
    WRAPS common_wait_for
)

add_unity_test(handlers
        SOURCES ${FW}/bootloader/handlers.c
        INCLUDES ${FW}/bootloader/include ${FW}/boot/include ${FW}/drivers/flash/include ${FW}/drivers/uart/include ${FW}/common/include ${FW}/logger/include
        WRAPS bootloader_erase_app bootloader_write_app image_validate image_get_entry bootloader_jump
)

# ---- host script tests: tools/upload.py against the real protocol.c on a pseudo-terminal ----
add_executable(proto_sim sim/proto_sim.c sim/pty.c ${FW}/bootloader/protocol.c ${FW}/common/common.c ${FW}/boot/boot.c)
target_include_directories(proto_sim PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/sim ${FW}/bootloader/include ${FW}/boot/include
        ${FW}/drivers/flash/include ${FW}/common/include ${FW}/logger/include)
target_link_libraries(proto_sim PRIVATE host_flags cmsis_host)

find_package(Python3 COMPONENTS Interpreter)
if (Python3_FOUND)
    add_test(NAME upload_script
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test_upload.py $<TARGET_FILE:proto_sim>)
endif ()

# ---- the Rust CLI (tools/app): its unit tests, and the built binary against proto_sim ----
find_program(CARGO cargo)
if (CARGO AND Python3_FOUND)
    set(CLI_DIR ${FW}/tools/app)
    add_test(NAME cli_build COMMAND ${CARGO} build --manifest-path ${CLI_DIR}/Cargo.toml)
    add_test(NAME cli_unit COMMAND ${CARGO} test --workspace --manifest-path ${CLI_DIR}/Cargo.toml)
    add_test(NAME cli_vs_sim
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test_cli_rust.py
                    $<TARGET_FILE:proto_sim> ${CLI_DIR}/target/debug/app)
    set_tests_properties(cli_build PROPERTIES FIXTURES_SETUP cli_binary)
    set_tests_properties(cli_unit cli_vs_sim PROPERTIES FIXTURES_REQUIRED cli_binary)
endif ()
