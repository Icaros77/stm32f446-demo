set(CMAKE_SYSTEM_NAME Generic) # bare metal, no OS
set(CMAKE_SYSTEM_PROCESSOR arm)

set(CMAKE_C_COMPILER arm-none-eabi-gcc)

# CMake tests the compiler by building a small program
# That link would fail, so only build a static library for the test
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)