add_library(regs INTERFACE)
target_include_directories(regs INTERFACE include)
target_link_libraries(regs INTERFACE cmsis)