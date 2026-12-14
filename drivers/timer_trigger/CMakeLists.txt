add_library(timer_trigger STATIC timer_trigger.c)
target_include_directories(timer_trigger PUBLIC include)
target_link_libraries(timer_trigger PRIVATE mcu PUBLIC regs)
