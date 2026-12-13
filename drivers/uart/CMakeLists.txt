add_library(uart STATIC uart.c)
target_include_directories(uart PUBLIC include)
target_link_libraries(uart PRIVATE mcu common PUBLIC regs)
