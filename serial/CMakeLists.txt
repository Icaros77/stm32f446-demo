add_library(serial STATIC serial.c)
target_include_directories(serial PUBLIC include)
target_link_libraries(serial PRIVATE mcu PUBLIC uart common)
