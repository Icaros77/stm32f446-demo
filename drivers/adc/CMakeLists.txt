add_library(adc STATIC adc.c adc_units.c)
target_include_directories(adc PUBLIC include)
target_link_libraries(adc PRIVATE mcu common PUBLIC regs)
