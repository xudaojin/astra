# astra_rcpputils: C++ utility layer over astra_rcutils (RAII, strings, files, dlopen).
# No communication, logging or clock knowledge by design (see docs/design/astra_rcpputils.md).

find_package(Threads REQUIRED)

astra_add_module(NAME astra_rcpputils
    SOURCES
    src/exceptions.cc
    src/filesystem.cc
    src/shared_library.cc
    src/thread_name.cc
    PUBLIC_DEPS astra::rcutils)

target_link_libraries(astra_rcpputils PRIVATE Threads::Threads)

astra_add_header_check(MODULE astra_rcpputils)

if (ASTRA_BUILD_TESTS)
    # A real shared object, so SharedLibrary exercises dlopen/dlsym instead of a stub.
    add_library(astra_rcpputils_test_plugin SHARED test/test_plugin.c)
    target_compile_options(astra_rcpputils_test_plugin PRIVATE -Wall -Wextra -Wpedantic)
    set_target_properties(astra_rcpputils_test_plugin PROPERTIES
        POSITION_INDEPENDENT_CODE ON
        C_VISIBILITY_PRESET default)

    astra_add_test(MODULE astra_rcpputils NAME scope_guard
        SOURCES test/test_scope_guard.cc DEPS Threads::Threads)
    astra_add_test(MODULE astra_rcpputils NAME strings
        SOURCES test/test_strings.cc DEPS Threads::Threads)
    astra_add_test(MODULE astra_rcpputils NAME filesystem
        SOURCES test/test_filesystem.cc DEPS Threads::Threads)
    astra_add_test(MODULE astra_rcpputils NAME exceptions
        SOURCES test/test_exceptions.cc DEPS Threads::Threads)
    astra_add_test(MODULE astra_rcpputils NAME thread_name
        SOURCES test/test_thread_name.cc DEPS Threads::Threads)
    astra_add_test(MODULE astra_rcpputils NAME asserts
        SOURCES test/test_asserts.cc DEPS Threads::Threads)
    astra_add_test(MODULE astra_rcpputils NAME shared_library
        SOURCES test/test_shared_library.cc DEPS Threads::Threads)

    add_dependencies(astra_rcpputils_shared_library_test astra_rcpputils_test_plugin)
    target_compile_definitions(astra_rcpputils_shared_library_test PRIVATE
        ASTRA_RCPPUTILS_TEST_PLUGIN_PATH=\"$<TARGET_FILE:astra_rcpputils_test_plugin>\")
endif ()
