add_library(app STATIC app.c)

target_include_directories(app PUBLIC include)

target_link_libraries(app PRIVATE mcu common PUBLIC serial i2c mpu6050 pwm servo regs)

# the analog side of the firmware: supply, temperature and a potentiometer from one ADC
add_library(adc_monitor STATIC adc_monitor.c)

target_include_directories(adc_monitor PUBLIC include)

target_link_libraries(adc_monitor PRIVATE mcu common PUBLIC adc)
