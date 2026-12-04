# astra_rmw: the only boundary between Astra and a concrete communication
# implementation, plus the backend plugin registry and the contract suite every
# backend must pass.
#
# Only Astra dependency: astra::rcutils (shared library loading). Explicitly not
# astra_logging (D2), not astra_typesupport, not astra_clock and no DDS SDK
# (docs/00-system-architecture.md §3).

find_package(Threads REQUIRED)

astra_add_module(NAME astra_rmw
    SOURCES
    src/types.cc
    src/qos.cc
    src/publisher.cc
    src/subscription.cc
    src/wait_set.cc
    src/guard_condition.cc
    src/participant.cc
    src/backend.cc
    src/backend_registry.cc
    PUBLIC_DEPS
    astra::rcutils
    PRIVATE_DEPS
    Threads::Threads
    ${CMAKE_DL_LIBS})

astra_add_header_check(MODULE astra_rmw)

if (ASTRA_BUILD_TESTS)
    find_package(GTest REQUIRED)

    # Test-only support target for the contract suite: it compiles the shared
    # TEST_P cases and carries the include path of testing/backend_contract.hpp.
    #
    # - testing/backend_contract.hpp lives outside include/ on purpose: it needs
    #   gtest, and install()/export() must never drag a test dependency into a
    #   production package.
    # - OBJECT, not STATIC: the TEST_P cases register themselves through static
    #   initializers, so an archive member nobody references would never be pulled
    #   in and the suite would silently run zero cases.
    # - not installed and not part of astraTargets: build tree only.
    add_library(astra_rmw_contract_testing OBJECT src/backend_contract.cc)
    astra_target_defaults(astra_rmw_contract_testing)
    target_include_directories(astra_rmw_contract_testing PUBLIC
        # "#include \"astra_rmw/testing/backend_contract.hpp\"" resolves against the
        # repository root; the module directory also allows the short
        # "testing/backend_contract.hpp" form inside astra_rmw itself.
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/..>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
    target_link_libraries(astra_rmw_contract_testing PUBLIC astra::rmw GTest::gtest)

    # Backend plugin fixtures: one valid plugin, one with a future ABI version and
    # one that is missing astra_rmw_backend_abi_version.
    foreach (_astra_plugin test_backend_plugin abi_mismatch_plugin missing_symbol_plugin)
        add_library(astra_rmw_${_astra_plugin} SHARED test/plugins/${_astra_plugin}.cc)
        astra_target_defaults(astra_rmw_${_astra_plugin})
        set_target_properties(astra_rmw_${_astra_plugin} PROPERTIES
            CXX_VISIBILITY_PRESET default
            POSITION_INDEPENDENT_CODE ON)
        target_link_libraries(astra_rmw_${_astra_plugin} PRIVATE astra::rmw)
    endforeach ()

    astra_add_test(MODULE astra_rmw NAME types
        SOURCES test/test_types.cc)

    astra_add_test(MODULE astra_rmw NAME qos
        SOURCES test/test_qos.cc)

    # The contract suite, run against the in-process reference backend. A new
    # backend adds its own instantiation of the same suite and nothing else.
    astra_add_test(MODULE astra_rmw NAME backend_contract
        SOURCES test/test_backend_contract.cc test/fake_backend.cc
        DEPS astra_rmw_contract_testing)

    astra_add_test(MODULE astra_rmw NAME fake_backend
        SOURCES test/test_fake_backend.cc test/fake_backend.cc)

    astra_add_test(MODULE astra_rmw NAME backend_registry
        SOURCES test/test_backend_registry.cc test/fake_backend.cc)

    target_compile_definitions(astra_rmw_backend_registry_test PRIVATE
        ASTRA_RMW_TEST_PLUGIN_PATH="$<TARGET_FILE:astra_rmw_test_backend_plugin>"
        ASTRA_RMW_ABI_MISMATCH_PLUGIN_PATH="$<TARGET_FILE:astra_rmw_abi_mismatch_plugin>"
        ASTRA_RMW_MISSING_SYMBOL_PLUGIN_PATH="$<TARGET_FILE:astra_rmw_missing_symbol_plugin>")
    add_dependencies(astra_rmw_backend_registry_test
        astra_rmw_test_backend_plugin
        astra_rmw_abi_mismatch_plugin
        astra_rmw_missing_symbol_plugin)

    # The suite blocks in Wait(-1) on purpose: a deadlock must fail the run
    # instead of hanging ctest.
    set_tests_properties(astra_rmw.backend_contract PROPERTIES TIMEOUT 180)
endif ()
