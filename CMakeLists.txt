cmake_minimum_required(VERSION 3.16)

# The version is written once, in libnima.yml, so there is none here.
project(ow
    LANGUAGES   C
    DESCRIPTION "1-Wire bus master on any GPIO pin, clocked by a timer interrupt, on the STM32 HAL"
    HOMEPAGE_URL "https://github.com/nimaltd/ow")

option(OW_BUILD_TESTS "Build the host unit tests" OFF)

# ow.h includes the platform main.h, which it does not ship, for the HAL's
# timer and GPIO types. Point OW_CONFIG_DIR at the folder holding it, normally
# Core/Inc in a CubeMX project. The tests supply a stub instead.
if(OW_BUILD_TESTS AND NOT DEFINED OW_CONFIG_DIR)
    set(OW_CONFIG_DIR "${CMAKE_CURRENT_SOURCE_DIR}/test/stub")
endif()

add_library(ow STATIC src/ow.c)
add_library(nimaltd::ow ALIAS ow)

target_include_directories(ow PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>)

target_compile_features(ow PUBLIC c_std_11)

if(DEFINED OW_CONFIG_DIR)
    target_include_directories(ow PUBLIC ${OW_CONFIG_DIR})
endif()

# ow waits and locks through osal. Add nimaltd/osal to the build as well, with
# add_subdirectory(osal), before or after this one. The tests use a fake osal
# instead, which lets them hold or refuse the mutex.
if(OW_BUILD_TESTS)
    target_include_directories(ow PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/test/fake)
else()
    target_link_libraries(ow PUBLIC nimaltd::osal)
endif()

if(OW_BUILD_TESTS)
    enable_testing()
    add_subdirectory(test)
endif()
