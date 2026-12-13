add_library(gpio STATIC gpio.c)
target_include_directories(gpio PUBLIC include)
target_link_libraries(gpio PRIVATE mcu common PUBLIC regs)