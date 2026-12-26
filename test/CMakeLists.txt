# The host tests, a CMake project of their own: python test/run_tests.py builds
# and runs them. The CMakeLists.txt at the top of the repository is the one for
# your application, and has nothing of the tests.
cmake_minimum_required(VERSION 3.16)
project(ow_tests LANGUAGES C)
enable_testing()

# ow as the tests build it. The stub main.h stands in for your project's, and the
# osal in fake/ for the real one.
add_library(ow STATIC ../src/ow.c)
target_include_directories(ow PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
    ${CMAKE_CURRENT_SOURCE_DIR}/stub
    ${CMAKE_CURRENT_SOURCE_DIR}/fake)
target_compile_features(ow PUBLIC c_std_11)

# Unity is vendored in test/unity. It is third party code, so it is built as its
# own target and is deliberately left out of this project's -Werror.
add_library(unity STATIC unity/unity.c)
target_include_directories(unity PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/unity)

# ow has no settings and reaches the RTOS only through osal, whose fake in fake/
# lets the tests hold or refuse the mutex at will. So one build covers it all.
# Each RTOS is osal's own tests to run.
add_executable(test_ow test_ow.c bus_model.c)
target_link_libraries(test_ow PRIVATE ow unity)
target_include_directories(test_ow PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/stub)

if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    set(OW_WARNINGS -Wall -Wextra -Wpedantic -Werror -Wundef -Wformat -Wformat-security)
    target_compile_options(ow PRIVATE ${OW_WARNINGS})
    target_compile_options(test_ow PRIVATE ${OW_WARNINGS})
endif()

add_test(NAME ow COMMAND test_ow)
