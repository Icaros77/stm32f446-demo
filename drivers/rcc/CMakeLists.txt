add_library(rcc STATIC rcc.c)
target_include_directories(rcc PUBLIC include)
target_link_libraries(rcc PRIVATE mcu common PUBLIC regs)