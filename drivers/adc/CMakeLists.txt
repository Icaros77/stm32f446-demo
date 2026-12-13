add_library(adc STATIC adc.c adc_units.c)
target_include_directories(adc PUBLIC include)

# The conversions use 64-bit division, which the chip has no instruction for: the compiler's own
# runtime (libgcc, not a C library) provides it. Named here, after the library that needs it, so it
# comes after it on the link line.
target_link_libraries(adc PRIVATE mcu common PUBLIC regs gcc)
