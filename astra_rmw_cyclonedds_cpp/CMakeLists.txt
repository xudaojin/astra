# astra_rmw_cyclonedds_cpp: the Cyclone DDS implementation of astra_rmw.
#
# Only Astra dependency of everything this module installs: astra::rmw. Third party:
# the Cyclone DDS C API (cyclone_dds::cyclone_dds) and, at build time only,
# cyclone_dds::idlc. Explicitly not astra_logging (docs/03 D2), not astra_rcl/rclcpp
# and not protobuf (docs/00-system-architecture.md §3). astra_typesupport -- together
# with the astra_idl generator its types are written for -- is a TEST ONLY dependency
# of the typed topic tests: the bounded decoder they publish with has to be the real
# one, but no target this module installs links either of them (see "typed topics").
#
# The envelope type is generated here, at build time, from the single IDL copy
# that lives in astra_rmw: no second IDL and no checked-in generated file
# (docs/02-wire-protocol.md §2).

# Cyclone DDS comes from this tree: astra_cyclonedds builds the vendored stack and
# publishes cyclone_dds::cyclone_dds / cyclone_dds::idlc, so nothing is searched
# for here. Only a tree without that module (or an installed consumer of this
# module alone) falls back to the installed package, which exports the same names.
if (TARGET cyclone_dds::cyclone_dds)
    set(_astra_cy_cyclone_from "vendored target of astra_cyclonedds")
else ()
    find_package(cyclone_dds REQUIRED CONFIG)
    set(_astra_cy_cyclone_from "package ${cyclone_dds_DIR}")
endif ()
message(STATUS "astra_rmw_cyclonedds_cpp: Cyclone DDS from ${_astra_cy_cyclone_from}")

find_package(Threads REQUIRED)

# --- generated envelope (build directory only) --------------------------------
set(_astra_cy_idl
    "${CMAKE_CURRENT_SOURCE_DIR}/../astra_rmw/include/astra/rmw/dds/wire_message.idl")
set(_astra_cy_generated "${CMAKE_CURRENT_BINARY_DIR}/generated/wire_message")
file(MAKE_DIRECTORY "${_astra_cy_generated}")

if (NOT TARGET cyclone_dds::idlc)
    message(FATAL_ERROR
        "astra_rmw_cyclonedds_cpp: cyclone_dds::idlc is missing; the wire envelope "
        "cannot be generated from ${_astra_cy_idl}")
endif ()

add_custom_command(
    OUTPUT
    "${_astra_cy_generated}/wire_message.c"
    "${_astra_cy_generated}/wire_message.h"
    COMMAND cyclone_dds::idlc -l c -o "${_astra_cy_generated}" "${_astra_cy_idl}"
    DEPENDS "${_astra_cy_idl}"
    COMMENT "idlc: astra::dds::WireMessage for the Cyclone DDS backend"
    VERBATIM)

# Generated code is third party input: it is built with the default flags, so the
# zero warning contract of this module only covers code the module owns.
add_library(astra_rmw_cyclonedds_cpp_wire STATIC "${_astra_cy_generated}/wire_message.c")
target_include_directories(astra_rmw_cyclonedds_cpp_wire PUBLIC "${_astra_cy_generated}")
target_link_libraries(astra_rmw_cyclonedds_cpp_wire PUBLIC cyclone_dds::cyclone_dds)
# The compiler this target runs is produced by a nested CMake project, so the
# generating step has to wait for it as well; linking the interface target already
# carries that order, but the generator runs before any link exists and must not
# depend on what happens to be linked.
if (ASTRA_CYCLONEDDS_BUILD_TARGET)
    add_dependencies(astra_rmw_cyclonedds_cpp_wire ${ASTRA_CYCLONEDDS_BUILD_TARGET})
endif ()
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
    src/endpoint_identity.cc
    src/graph_query.cc
    src/qos_mapping.cc
    src/wire_codec.cc
    src/typed_codec.cc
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
    cyclone_dds::cyclone_dds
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
    cyclone_dds::cyclone_dds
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

    # The endpoint identity every writer/reader publishes in USER_DATA, and the graph query that
    # reads it back out of the builtin topics.
    astra_add_test(MODULE astra_rmw_cyclonedds_cpp NAME endpoint_identity
        SOURCES test/test_endpoint_identity.cc
        DEPS astra_rmw_cyclonedds_cpp_core)

    astra_add_test(MODULE astra_rmw_cyclonedds_cpp NAME graph_query
        SOURCES test/test_graph_query.cc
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
        lifecycle endpoint_identity graph_query)
        target_include_directories(astra_rmw_cyclonedds_cpp_${_astra_cy_test_include}_test PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/src")
    endforeach ()

    # LoadLibrary() on the .so this build just produced.
    astra_add_test(MODULE astra_rmw_cyclonedds_cpp NAME plugin_load
        SOURCES test/test_plugin_load.cc)
    add_dependencies(astra_rmw_cyclonedds_cpp_plugin_load_test astra_rmw_cyclonedds_cpp)
    target_compile_definitions(astra_rmw_cyclonedds_cpp_plugin_load_test PRIVATE
        ASTRA_RMW_CYCLONEDDS_PLUGIN_PATH="$<TARGET_FILE:astra_rmw_cyclonedds_cpp>")

    # --- typed topics ----------------------------------------------------------
    #
    # A typed topic is a real DDS type, so its fixtures run through the same two build
    # time tools as an application's own .idl:
    #   astra_idl_gen (through astra_generate_idl_types) -> the C++ structs and the schema
    #       tables, i.e. the bounded decoder a typed writer validates its bytes with;
    #   idlc -l c (also through astra_generate_idl_types) -> the C structs of the fixture
    #       and the dds_topic_descriptor_t the topic is created from.
    #
    # Both are TEST ONLY dependencies: the decoder has to be the real one, because an
    # accept-all stub would disable the gate in exactly the cases that exist to prove it
    # refuses forged bytes (docs/design/astra_rmw_cyclonedds_cpp.md 3.7). Nothing this
    # module installs links astra_typesupport or depends on the generator -- the backend
    # includes only the schema ABI header, and its descriptor comes from idlc.
    #
    # The fixture carries sequence<float>, a nested struct (plain and inside a fixed size
    # array) and an @optional member; the cross process pair uses
    # aos.status.msg.DeviceInfo of examples/idl/status.idl, the migration fixture of
    # docs/08-type-model.md.
    if (NOT COMMAND astra_generate_idl_types)
        message(STATUS
            "astra_rmw_cyclonedds_cpp: astra_generate_idl_types is not available, so the typed "
            "topic tests are not registered (add astra_idl to ASTRA_ONLY)")
    else ()
        set(_astra_cy_typed_idl "${CMAKE_CURRENT_SOURCE_DIR}/test/idl/typed_topic.idl")
        set(_astra_cy_status_idl "${CMAKE_CURRENT_SOURCE_DIR}/../examples/idl/status.idl")

        astra_add_test(MODULE astra_rmw_cyclonedds_cpp NAME typed_topic
            SOURCES test/test_typed_topic.cc
            DEPS astra_rmw_cyclonedds_cpp_core astra::typesupport)
        astra_generate_idl_types(TARGET astra_rmw_cyclonedds_cpp_typed_topic_test
            IDLS "${_astra_cy_typed_idl}")
        target_include_directories(astra_rmw_cyclonedds_cpp_typed_topic_test PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/src")

        # --- cross process typed topic -----------------------------------------
        #
        # The typed path has to cross a process boundary: one process publishes a real DDS
        # type, the other one receives it on a topic it created from the same descriptor,
        # field by field (docs/design/astra_rmw_cyclonedds_cpp.md 7.2a).
        foreach (_astra_cy_typed_program publisher subscriber)
            set(_astra_cy_typed_target
                astra_rmw_cyclonedds_cpp_cross_process_typed_${_astra_cy_typed_program})
            add_executable(${_astra_cy_typed_target}
                test/cross_process_typed_${_astra_cy_typed_program}.cc)
            astra_target_defaults(${_astra_cy_typed_target})
            target_include_directories(${_astra_cy_typed_target} PRIVATE
                "${CMAKE_CURRENT_SOURCE_DIR}/include")
            # astra::typesupport for the schema table of the fixture. Only the publisher half
            # builds a bounded decoder out of it; the reader half takes the same type without
            # one, which is what shows a subscription needs none.
            target_link_libraries(${_astra_cy_typed_target} PRIVATE
                astra_rmw_cyclonedds_cpp_core astra::typesupport)
            astra_generate_idl_types(TARGET ${_astra_cy_typed_target}
                IDLS "${_astra_cy_status_idl}")
        endforeach ()

        add_test(NAME astra_rmw_cyclonedds_cpp.cross_process_typed
            COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/test/run_cross_process.sh"
            "$<TARGET_FILE:astra_rmw_cyclonedds_cpp_cross_process_typed_subscriber>"
            "$<TARGET_FILE:astra_rmw_cyclonedds_cpp_cross_process_typed_publisher>"
            "5")
        set_tests_properties(astra_rmw_cyclonedds_cpp.cross_process_typed PROPERTIES TIMEOUT 60)
    endif ()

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

    # --- cross process graph query ---------------------------------------------
    #
    # The graph query has to cross a process boundary, not only a participant one: the host
    # process creates a writer and a reader, the observer process has a participant and nothing
    # else, and reads the topic, the endpoint counts and the endpoint identity out of DDS
    # discovery (docs/design/astra_rmw_cyclonedds_cpp.md §7.2).
    add_executable(astra_rmw_cyclonedds_cpp_cross_process_graph_host
        test/cross_process_graph_host.cc)
    astra_target_defaults(astra_rmw_cyclonedds_cpp_cross_process_graph_host)
    target_include_directories(astra_rmw_cyclonedds_cpp_cross_process_graph_host PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/test)
    target_link_libraries(astra_rmw_cyclonedds_cpp_cross_process_graph_host PRIVATE
        astra::rmw_cyclonedds_cpp)

    add_executable(astra_rmw_cyclonedds_cpp_cross_process_graph_observer
        test/cross_process_graph_observer.cc)
    astra_target_defaults(astra_rmw_cyclonedds_cpp_cross_process_graph_observer)
    target_include_directories(astra_rmw_cyclonedds_cpp_cross_process_graph_observer PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/test)
    target_link_libraries(astra_rmw_cyclonedds_cpp_cross_process_graph_observer PRIVATE
        astra::rmw_cyclonedds_cpp)

    add_test(NAME astra_rmw_cyclonedds_cpp.cross_process_graph
        COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/test/run_cross_process_graph.sh"
        "$<TARGET_FILE:astra_rmw_cyclonedds_cpp_cross_process_graph_host>"
        "$<TARGET_FILE:astra_rmw_cyclonedds_cpp_cross_process_graph_observer>")
    set_tests_properties(astra_rmw_cyclonedds_cpp.cross_process_graph PROPERTIES TIMEOUT 60)
endif ()