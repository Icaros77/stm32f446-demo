add_executable(bootloader ${CMAKE_SOURCE_DIR}/startup.c main.c bootloader.c app_flash.c protocol.c serial_transport.c handlers.c)
target_include_directories(bootloader PRIVATE include)
target_link_libraries(bootloader PRIVATE mcu logger common board flash gpio rcc uart serial systick boot PUBLIC regs)
target_link_options(bootloader PRIVATE
        -T${CMAKE_CURRENT_SOURCE_DIR}/bootloader.ld
        -Wl,-Map=${CMAKE_BINARY_DIR}/bootloader.map)

set_target_properties(bootloader PROPERTIES
        SUFFIX ".elf"
        LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/bootloader.ld)

add_custom_command(TARGET bootloader POST_BUILD
    COMMAND arm-none-eabi-size $<TARGET_FILE:bootloader>
)

add_custom_target(flash_bootloader
        COMMAND probe-rs download --chip STM32F446RETx --verify $<TARGET_FILE:bootloader>
        COMMAND probe-rs reset --chip STM32F446RETx
        DEPENDS bootloader)