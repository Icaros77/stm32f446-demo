add_library(dma_ring STATIC dma_ring.c)
target_include_directories(dma_ring PUBLIC include)
target_link_libraries(dma_ring PRIVATE mcu PUBLIC dma)
