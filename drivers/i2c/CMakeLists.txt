add_library(i2c STATIC i2c.c)
target_include_directories(i2c PUBLIC include)
target_link_libraries(i2c PRIVATE mcu common PUBLIC regs)