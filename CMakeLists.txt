cmake_minimum_required(VERSION 3.16)

# For a CMake project that does not use libnima. In your CMakeLists.txt:
#
#   add_subdirectory(osal)
#   add_subdirectory(ow)
#   target_link_libraries(${CMAKE_PROJECT_NAME} nimaltd::ow)
#
# INTERFACE on purpose, the same kind of target libnima writes: ow.c is
# compiled as part of your own target, so it finds main.h and the HAL with your
# include paths and defines. The host tests are a project of their own, in test/.

add_library(ow_lib INTERFACE)
add_library(nimaltd::ow ALIAS ow_lib)

target_sources(ow_lib INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/src/ow.c)
target_include_directories(ow_lib INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_features(ow_lib INTERFACE c_std_11)

# ow waits and locks through osal. Add it to the build as well, with
# add_subdirectory(osal), before or after this one.
target_link_libraries(ow_lib INTERFACE nimaltd::osal)
