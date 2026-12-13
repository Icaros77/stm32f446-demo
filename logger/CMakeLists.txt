add_library(logger STATIC logger.c)
target_include_directories(logger PUBLIC include)
target_link_libraries(logger PRIVATE mcu)