add_library(fault STATIC fault.c)

target_include_directories(fault PUBLIC include)
target_link_libraries(fault PRIVATE mcu PUBLIC regs)