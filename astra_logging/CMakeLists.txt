# astra_logging: unified logging facade with pluggable sinks.
# Only Astra dependency: astra_rcutils (wall clock, pid/tid, error state).

find_package(Threads REQUIRED)

astra_add_module(NAME astra_logging
    SOURCES
    src/kind.cc
    src/format.cc
    src/sink.cc
    src/logger.cc
    src/logging.cc
    src/alog.cc
    PUBLIC_DEPS astra::rcutils
    PRIVATE_DEPS Threads::Threads)

astra_add_header_check(MODULE astra_logging)

if (ASTRA_BUILD_TESTS)
    # Structural guard (same shape as astra.structure.* / astra.style.*): the macro family
    # is closed at six names, and the deleted named variant is spelled nowhere.
    add_test(NAME astra_logging.macro_family
        COMMAND ${CMAKE_COMMAND}
            -DASTRA_SOURCE_DIR=${CMAKE_SOURCE_DIR}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/test/check_macro_family.cmake)

    astra_add_test(MODULE astra_logging NAME format
        SOURCES test/test_format.cc)
    astra_add_test(MODULE astra_logging NAME kind
        SOURCES test/test_kind.cc DEPS Threads::Threads)
    astra_add_test(MODULE astra_logging NAME defaults
        SOURCES test/test_defaults.cc DEPS Threads::Threads)
    astra_add_test(MODULE astra_logging NAME sink
        SOURCES test/test_sink.cc DEPS Threads::Threads)
    astra_add_test(MODULE astra_logging NAME logger
        SOURCES test/test_logger.cc DEPS Threads::Threads)
    astra_add_test(MODULE astra_logging NAME logging
        SOURCES test/test_logging.cc DEPS Threads::Threads)
    astra_add_test(MODULE astra_logging NAME async
        SOURCES test/test_async.cc DEPS Threads::Threads)
    astra_add_test(MODULE astra_logging NAME alog
        SOURCES test/test_alog.cc DEPS Threads::Threads)
    astra_add_test(MODULE astra_logging NAME thread
        SOURCES test/test_thread.cc DEPS Threads::Threads)
endif ()
