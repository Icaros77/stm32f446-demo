add_library(flash STATIC flash.c)
target_include_directories(flash PUBLIC include)
target_link_libraries(flash PRIVATE mcu common PUBLIC regs)