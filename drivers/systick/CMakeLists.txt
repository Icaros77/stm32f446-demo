add_library(systick STATIC systick.c)
target_include_directories(systick PUBLIC include)
target_link_libraries(systick PRIVATE mcu PUBLIC regs)