add_library(app STATIC app.c)

target_include_directories(app PUBLIC include)

target_link_libraries(app PRIVATE mcu common PUBLIC serial i2c mpu6050 pwm servo regs)

# the analog side of the firmware: supply, temperature and a potentiometer from one ADC
add_library(adc_monitor STATIC adc_monitor.c)

target_include_directories(adc_monitor PUBLIC include)

target_link_libraries(adc_monitor PRIVATE mcu common PUBLIC adc)

# a microphone as a stream of samples: the scan, its timer and the ring that follows the buffer, the
# level maths on a block of them, and the line that reports both
add_library(mic STATIC mic.c mic_level.c mic_report.c)

target_include_directories(mic PUBLIC include)

target_link_libraries(mic PRIVATE mcu common PUBLIC adc_dma timer_trigger dma_ring)
