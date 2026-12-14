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
    set(OW_WARNINGS -Wall -Wextra -Wpedantic -Werror -Wundef)
    target_compile_options(ow PRIVATE ${OW_WARNINGS})
    target_compile_options(test_ow PRIVATE ${OW_WARNINGS})
endif()

add_test(NAME ow COMMAND test_ow)
