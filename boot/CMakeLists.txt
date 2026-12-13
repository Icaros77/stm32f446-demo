add_library(boot STATIC boot.c)
target_include_directories(boot PUBLIC include)
target_link_libraries(boot PRIVATE mcu common)