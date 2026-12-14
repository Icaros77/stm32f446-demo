add_library(adc_dma STATIC adc_dma.c)
target_include_directories(adc_dma PUBLIC include)
target_link_libraries(adc_dma PRIVATE mcu PUBLIC adc dma)
