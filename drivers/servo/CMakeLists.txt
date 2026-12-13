add_library(servo STATIC servo.c)
target_include_directories(servo PUBLIC include)
target_link_libraries(servo PRIVATE mcu PUBLIC pwm)