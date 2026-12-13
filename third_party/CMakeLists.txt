# ST CMSIS headers for the STM32F446RE. Link this to get <stm32f4xx.h>.
add_library(cmsis INTERFACE)
target_include_directories(cmsis SYSTEM INTERFACE
        ${CMAKE_CURRENT_LIST_DIR}/cmsis-device-f4/Include
        ${CMAKE_CURRENT_LIST_DIR}/cmsis_core/Include)
target_compile_definitions(cmsis INTERFACE STM32F446xx)
