add_library(dma STATIC dma.c)
target_include_directories(dma PUBLIC include)
target_link_libraries(dma PRIVATE mcu common PUBLIC regs)