# astra_rcutils: bottom-most Astra module (C ABI infrastructure, no Astra dependencies).

find_package(Threads REQUIRED)

astra_add_module(NAME astra_rcutils
    SOURCES
    src/allocator.cc
    src/error_handling.cc
    src/string.cc
    src/string_array.cc
    src/time.cc
    src/env.cc
    src/filesystem.cc
    src/process.cc
    src/shared_library.cc)

target_link_libraries(astra_rcutils PRIVATE Threads::Threads ${CMAKE_DL_LIBS})

astra_add_header_check(MODULE astra_rcutils)

if (ASTRA_BUILD_TESTS)
    add_library(astra_rcutils_test_plugin SHARED test/test_plugin.c)
    target_compile_options(astra_rcutils_test_plugin PRIVATE -Wall -Wextra -Wpedantic)
    set_target_properties(astra_rcutils_test_plugin PROPERTIES
        POSITION_INDEPENDENT_CODE ON
        C_VISIBILITY_PRESET default)

    astra_add_test(MODULE astra_rcutils NAME allocator
        SOURCES test/test_allocator.cc DEPS Threads::Threads)
    astra_add_test(MODULE astra_rcutils NAME error_handling
        SOURCES test/test_error_handling.cc DEPS Threads::Threads)
    astra_add_test(MODULE astra_rcutils NAME string
        SOURCES test/test_string.cc DEPS Threads::Threads)
    astra_add_test(MODULE astra_rcutils NAME string_array
        SOURCES test/test_string_array.cc DEPS Threads::Threads)
    astra_add_test(MODULE astra_rcutils NAME time
        SOURCES test/test_time.cc DEPS Threads::Threads)
    astra_add_test(MODULE astra_rcutils NAME env
        SOURCES test/test_env.cc DEPS Threads::Threads)
    astra_add_test(MODULE astra_rcutils NAME filesystem
        SOURCES test/test_filesystem.cc DEPS Threads::Threads)
    astra_add_test(MODULE astra_rcutils NAME process
        SOURCES test/test_process.cc DEPS Threads::Threads)
    astra_add_test(MODULE astra_rcutils NAME shared_library
        SOURCES test/test_shared_library.cc DEPS Threads::Threads)

    add_dependencies(astra_rcutils_shared_library_test astra_rcutils_test_plugin)
    target_compile_definitions(astra_rcutils_shared_library_test PRIVATE
        ASTRA_RCUTILS_TEST_PLUGIN_PATH=\"$<TARGET_FILE:astra_rcutils_test_plugin>\")
endif ()
