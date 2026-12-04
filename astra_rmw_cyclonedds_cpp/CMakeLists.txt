# astra_rmw_cyclonedds_cpp: the Cyclone DDS implementation of astra_rmw.
#
# Only Astra dependency: astra::rmw. Third party: the Cyclone DDS C API
# (CycloneDDS::ddsc) and, at build time only, idlc. Explicitly not astra_logging
# (docs/03 D2), not astra_rcl/rclcpp, not astra_typesupport and not protobuf
# (docs/00-system-architecture.md §3).
#
# The envelope type is generated here, at build time, from the single IDL copy
# that lives in astra_rmw: no second IDL and no checked-in generated file
# (docs/02-wire-protocol.md §2).

find_package(CycloneDDS REQUIRED)
find_package(Threads REQUIRED)

# --- generated envelope (build directory only) --------------------------------
set(_astra_cy_idl
    "${CMAKE_CURRENT_SOURCE_DIR}/../astra_rmw/include/astra/rmw/dds/wire_message.idl")
set(_astra_cy_generated "${CMAKE_CURRENT_BINARY_DIR}/generated/wire_message")
file(MAKE_DIRECTORY "${_astra_cy_generated}")

if (NOT TARGET CycloneDDS::idlc)
    message(FATAL_ERROR
        "astra_rmw_cyclonedds_cpp: CycloneDDS::idlc is missing; the wire envelope "
        "cannot be generated from ${_astra_cy_idl}")
endif ()

add_custom_command(
    OUTPUT
    "${_astra_cy_generated}/wire_message.c"
    "${_astra_cy_generated}/wire_message.h"
    COMMAND CycloneDDS::idlc -l c -o "${_astra_cy_generated}" "${_astra_cy_idl}"
    DEPENDS "${_astra_cy_idl}"
    COMMENT "idlc: astra::dds::WireMessage for the Cyclone DDS backend"
    VERBATIM)

# Generated code is third party input: it is built with the default flags, so the
# zero warning contract of this module only covers code the module owns.
add_library(astra_rmw_cyclonedds_cpp_wire STATIC "${_astra_cy_generated}/wire_message.c")
target_include_directories(astra_rmw_cyclonedds_cpp_wire PUBLIC "${_astra_cy_generated}")
target_link_libraries(astra_rmw_cyclonedds_cpp_wire PUBLIC CycloneDDS::ddsc)
set_target_properties(astra_rmw_cyclonedds_cpp_wire PROPERTIES
    POSITION_INDEPENDENT_CODE ON)

# --- implementation (static, shared by the plugin and its unit tests) ---------
#
# The plugin is a .so built from these same objects; the unit tests link this
# archive so they can reach the internal headers (wire_codec.hpp and friends)
# without exporting them from the plugin ABI.
add_library(astra_rmw_cyclonedds_cpp_core STATIC
    src/dds_error.cc
    src/topic_naming.cc
    src/qos_mapping.cc
    src/wire_codec.cc
    src/participant_state.cc
    src/watched_entity.cc
    src/guard_condition.cc
    src/publisher.cc
    src/subscription.cc
    src/wait_set.cc
    src/participant.cc
    src/backend.cc)
astra_target_defaults(astra_rmw_cyclonedds_cpp_core)
target_include_directories(astra_rmw_cyclonedds_cpp_core PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(astra_rmw_cyclonedds_cpp_core PUBLIC
    astra::rmw
    astra_rmw_cyclonedds_cpp_wire
    CycloneDDS::ddsc
    Threads::Threads)

# Everything except the three plugin entry points stays inside the .so: a hidden
# default keeps the module's own classes, symbols and RTTI out of the dynamic
# symbol table, so a test binary that links both the .so and the static core can
# never resolve a call to the wrong copy.
set_target_properties(astra_rmw_cyclonedds_cpp_core PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)

# --- the plugin --------------------------------------------------------------
astra_add_module(NAME astra_rmw_cyclonedds_cpp TYPE SHARED NO_INSTALL_DETAIL
    SOURCES
    src/backend_plugin.cc
    PUBLIC_DEPS
    astra::rmw
    PRIVATE_DEPS
    astra_rmw_cyclonedds_cpp_core
    CycloneDDS::ddsc
    Threads::Threads)

set_target_properties(astra_rmw_cyclonedds_cpp PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    OUTPUT_NAME astra_rmw_cyclonedds_cpp)

astra_add_header_check(MODULE astra_rmw_cyclonedds_cpp)

if (ASTRA_BUILD_TESTS)
    find_package(GTest REQUIRED)

    astra_add_test(MODULE astra_rmw_cyclonedds_cpp NAME topic_naming
        SOURCES test/test_topic_naming.cc
        DEPS astra_rmw_cyclonedds_cpp_core)

    astra_add_test(MODULE astra_rmw_cyclonedds_cpp NAME qos_mapping
        SOURCES test/test_qos_mapping.cc
        DEPS astra_rmw_cyclonedds_cpp_core)

    astra_add_test(MODULE astra_rmw_cyclonedds_cpp NAME wire_codec
        SOURCES test/test_wire_codec.cc
        DEPS astra_rmw_cyclonedds_cpp_core)

    astra_add_test(MODULE astra_rmw_cyclonedds_cpp NAME dds_round_trip
        SOURCES test/test_dds_round_trip.cc
        DEPS astra_rmw_cyclonedds_cpp_core)

    astra_add_test(MODULE astra_rmw_cyclonedds_cpp NAME schema_guard
        SOURCES test/test_schema_guard.cc
        DEPS astra_rmw_cyclonedds_cpp_core)

    astra_add_test(MODULE astra_rmw_cyclonedds_cpp NAME discovery_semantics
        SOURCES test/test_discovery_semantics.cc
        DEPS astra_rmw_cyclonedds_cpp_core)

    astra_add_test(MODULE astra_rmw_cyclonedds_cpp NAME lifecycle
        SOURCES test/test_lifecycle.cc
        DEPS astra_rmw_cyclonedds_cpp_core)
    # A blocked Wait() must be released by participant destruction; if that ever
    # regresses the case would hang instead of failing, so it needs a timeout of its own.
    set_tests_properties(astra_rmw_cyclonedds_cpp.lifecycle PROPERTIES TIMEOUT 60)

    # The whole point of the plugin boundary: the 11 contract cases of astra_rmw, run
    # against the freshly built .so through its exported factory. No file of
    # astra_rmw changes for this.
    astra_add_test(MODULE astra_rmw_cyclonedds_cpp NAME backend_contract
        SOURCES test/test_backend_contract.cc
        DEPS astra_rmw_contract_testing)
    add_dependencies(astra_rmw_cyclonedds_cpp_backend_contract_test astra_rmw_cyclonedds_cpp)
    # The suite blocks in Wait(-1) on purpose: a deadlock must fail, not hang ctest.
    set_tests_properties(astra_rmw_cyclonedds_cpp.backend_contract PROPERTIES TIMEOUT 180)

    # The unit tests link the core archive and reach its internal headers; those
    # headers stay out of include/ and out of the plugin ABI.
    foreach (_astra_cy_test_include
        topic_naming qos_mapping wire_codec dds_round_trip schema_guard discovery_semantics
        lifecycle)
        target_include_directories(astra_rmw_cyclonedds_cpp_${_astra_cy_test_include}_test PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/src")
    endforeach ()

    # LoadLibrary() on the .so this build just produced.
    astra_add_test(MODULE astra_rmw_cyclonedds_cpp NAME plugin_load
        SOURCES test/test_plugin_load.cc)
    add_dependencies(astra_rmw_cyclonedds_cpp_plugin_load_test astra_rmw_cyclonedds_cpp)
    target_compile_definitions(astra_rmw_cyclonedds_cpp_plugin_load_test PRIVATE
        ASTRA_RMW_CYCLONEDDS_PLUGIN_PATH="$<TARGET_FILE:astra_rmw_cyclonedds_cpp>")

    # --- cross process end to end ----------------------------------------------
    add_executable(astra_rmw_cyclonedds_cpp_cross_process_subscriber
        test/cross_process_subscriber.cc)
    astra_target_defaults(astra_rmw_cyclonedds_cpp_cross_process_subscriber)
    target_include_directories(astra_rmw_cyclonedds_cpp_cross_process_subscriber PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/test)
    target_link_libraries(astra_rmw_cyclonedds_cpp_cross_process_subscriber PRIVATE
        astra::rmw_cyclonedds_cpp)

    add_executable(astra_rmw_cyclonedds_cpp_cross_process_publisher
        test/cross_process_publisher.cc)
    astra_target_defaults(astra_rmw_cyclonedds_cpp_cross_process_publisher)
    target_include_directories(astra_rmw_cyclonedds_cpp_cross_process_publisher PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/test)
    target_link_libraries(astra_rmw_cyclonedds_cpp_cross_process_publisher PRIVATE
        astra::rmw_cyclonedds_cpp)

    add_test(NAME astra_rmw_cyclonedds_cpp.cross_process
        COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/test/run_cross_process.sh"
        "$<TARGET_FILE:astra_rmw_cyclonedds_cpp_cross_process_subscriber>"
        "$<TARGET_FILE:astra_rmw_cyclonedds_cpp_cross_process_publisher>"
        "5")
    set_tests_properties(astra_rmw_cyclonedds_cpp.cross_process PROPERTIES TIMEOUT 30)
endif ()
