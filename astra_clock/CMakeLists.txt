# astra_clock: time abstraction (system / steady / simulation clocks, jump events).
# Only Astra dependency: astra::rcutils (nanosecond clock reads and error state).

find_package(Threads REQUIRED)

astra_add_module(NAME astra_clock
    SOURCES
    src/time.cc
    src/posix_clock.cc
    src/system_clock.cc
    src/steady_clock.cc
    src/clock_event.cc
    src/simulation_clock.cc
    src/time_source.cc
    PUBLIC_DEPS
    Threads::Threads
    PRIVATE_DEPS
    astra::rcutils)

astra_add_header_check(MODULE astra_clock)

if (ASTRA_BUILD_TESTS)
    astra_add_test(MODULE astra_clock NAME time
        SOURCES test/test_time.cc)
    astra_add_test(MODULE astra_clock NAME clock_event
        SOURCES test/test_clock_event.cc)
    astra_add_test(MODULE astra_clock NAME simulation_clock
        SOURCES test/test_simulation_clock.cc DEPS Threads::Threads)
    astra_add_test(MODULE astra_clock NAME system_steady_clock
        SOURCES test/test_system_steady_clock.cc DEPS Threads::Threads)
    astra_add_test(MODULE astra_clock NAME time_source
        SOURCES test/test_time_source.cc)

    # A deadlocked simulation clock must fail instead of hanging the run.
    set_tests_properties(astra_clock.simulation_clock PROPERTIES TIMEOUT 60)
endif ()
