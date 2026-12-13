add_library(app STATIC app.c)

target_include_directories(app PUBLIC include)

target_link_libraries(app PRIVATE mcu common PUBLIC serial i2c mpu6050 pwm servo regs)