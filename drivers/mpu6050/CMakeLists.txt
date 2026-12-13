add_library(mpu6050 STATIC mpu6050.c)
target_include_directories(mpu6050 PUBLIC include)
target_link_libraries(mpu6050 PRIVATE mcu PUBLIC i2c)