# astra_logging: unified logging facade with pluggable sinks.
# Only Astra dependency: astra_rcutils (wall clock, pid/tid, error state).

find_package(Threads REQUIRED)

astra_add_module(NAME astra_logging
    SOURCES
    src/severity.cc
    src/format.cc
    src/sink.cc
    src/logger.cc
    src/logging.cc
    src/alog.cc
    PUBLIC_DEPS astra::rcutils
    PRIVATE_DEPS Threads::Threads)

astra_add_header_check(MODULE astra_logging)

if (ASTRA_BUILD_TESTS)
    astra_add_test(MODULE astra_logging NAME format
        SOURCES test/test_format.cc)
    astra_add_test(MODULE astra_logging NAME severity
        SOURCES test/test_severity.cc DEPS Threads::Threads)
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
