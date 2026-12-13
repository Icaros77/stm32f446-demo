
add_library(common STATIC common.c assert_failed.c ring_buffer.c string.c)

target_include_directories(common PUBLIC include)

target_link_libraries(common PRIVATE mcu)