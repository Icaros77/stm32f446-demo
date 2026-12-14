add_library(serial STATIC serial.c serial_dma.c)
target_include_directories(serial PUBLIC include)
target_link_libraries(serial PRIVATE mcu PUBLIC uart uart_dma dma_ring common)
