add_library(pwm STATIC pwm.c)
target_include_directories(pwm PUBLIC include)
target_link_libraries(pwm PRIVATE mcu PUBLIC regs)