add_library(uart_dma STATIC uart_dma.c)
target_include_directories(uart_dma PUBLIC include)
target_link_libraries(uart_dma PRIVATE mcu PUBLIC uart dma)
