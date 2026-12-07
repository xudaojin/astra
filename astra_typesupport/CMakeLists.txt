# astra_typesupport: runtime identity of a message (type name + schema hash) and
# its byte conversion.
#
# Only Astra dependency: astra::rcutils (thread local error state). No third party
# runtime: the codec is header only, the schema tables and the ops tables are compiled
# into the generated code of the message (docs/03-decisions.md D22 retired the protobuf
# path, so there is no protobuf runtime on the interface any more). No DDS, no
# rcl/rmw/rclcpp, no logging, no clock.

find_package(Threads REQUIRED)

astra_add_module(NAME astra_typesupport
    SOURCES
    src/type_support.cc
    src/type_registry.cc
    src/idl_type_support_bridge.cc
    PUBLIC_DEPS
    astra::rcutils
    Threads::Threads)

# The IDL path (include/astra/typesupport/idl_type_support.hpp) includes the frozen
# schema ABI header of astra_idl (astra/idl/idl_type_descriptor.hpp,
# docs/08-type-model.md §2). That header is header only, and the descriptor tables it
# describes are compiled into whatever includes the generated headers, so this is an
# include path and not a link dependency: naming astra::idl here would put the code
# generator (protoc, the Cyclone IDL parser) on the link line and in the package
# dependencies of a runtime module. An installed consumer resolves the header from the
# shared <prefix>/include, because both modules install into it.
set(ASTRA_IDL_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../astra_idl/include" CACHE PATH
    "astra_idl include directory that carries astra/idl/idl_type_descriptor.hpp")
if (NOT EXISTS "${ASTRA_IDL_INCLUDE_DIR}/astra/idl/idl_type_descriptor.hpp")
    message(FATAL_ERROR
        "astra_typesupport: ${ASTRA_IDL_INCLUDE_DIR} does not carry "
        "astra/idl/idl_type_descriptor.hpp. Point -DASTRA_IDL_INCLUDE_DIR at an installed "
        "astra_idl (docs/08-type-model.md §2 defines that header as the schema ABI).")
endif ()
target_include_directories(astra_typesupport PUBLIC
    "$<BUILD_INTERFACE:${ASTRA_IDL_INCLUDE_DIR}>")

astra_add_header_check(MODULE astra_typesupport)

if (ASTRA_BUILD_TESTS)
    # --- the test-only message package: real astra_idl_gen output ----------------
    #
    # test/idl/vehicle_state.idl is the successor of the .proto the tests used to
    # compile with protoc, and it is generated once per test target that needs it
    # (astra_generate_idl_types attaches the generated translation units to an
    # existing target). TYPE_SUPPORT_BRIDGE adds <stem>_type_support.cc, the one
    # translation unit of the target that instantiates the XCDR1 codec and defines the
    # IdlTypeSupportOps table; every case below reaches the type through that table and
    # never includes the codec header, which keeps the XCDR1 codec out of the test
    # translation units the way astra_rcl/astra_rmw see the runtime
    # (docs/design/astra_typesupport.md §9.1, §9.10). The two headers may share a
    # translation unit since docs/03-decisions.md D23; test_type_support_handle_tu
    # pins that.
    set(_astra_ts_test_idl "${CMAKE_CURRENT_SOURCE_DIR}/test/idl/vehicle_state.idl")

    astra_add_test(MODULE astra_typesupport NAME type_support
        SOURCES test/test_type_support.cc)

    astra_add_test(MODULE astra_typesupport NAME idl_type_support_bridge
        SOURCES test/test_idl_type_support_bridge.cc)
    astra_generate_idl_types(TARGET astra_typesupport_idl_type_support_bridge_test
        IDLS "${_astra_ts_test_idl}" TYPE_SUPPORT_BRIDGE)

    astra_add_test(MODULE astra_typesupport NAME message_deleter
        SOURCES test/test_message_deleter.cc)
    astra_generate_idl_types(TARGET astra_typesupport_message_deleter_test
        IDLS "${_astra_ts_test_idl}" TYPE_SUPPORT_BRIDGE)

    astra_add_test(MODULE astra_typesupport NAME type_registry
        SOURCES test/test_type_registry.cc DEPS Threads::Threads)

    astra_add_test(MODULE astra_typesupport NAME generated_sample
        SOURCES test/test_idl_generated_sample.cc)
    astra_generate_idl_types(TARGET astra_typesupport_generated_sample_test
        IDLS "${_astra_ts_test_idl}" TYPE_SUPPORT_BRIDGE)

    # A deadlocked shared_mutex must fail instead of hanging the run.
    set_tests_properties(astra_typesupport.type_registry PROPERTIES TIMEOUT 120)

    # --- the IDL path: schema table driven XCDR1 codec (docs/design/astra_typesupport.md
    # "IDL 类型支持") -------------------------------------------------------------
    #
    # Both fixtures are generated from the same .idl files at build time, so the tests
    # cannot drift away from the inputs:
    #   astra_idl_gen (through astra_generate_idl_types) -> the C++ structs and the
    #       schema tables the codec consumes;
    #   idlc -l c (also through astra_generate_idl_types) -> the C structs plus
    #       dds_topic_descriptor_t that Cyclone's own CDR stream writer consumes, used by
    #       the differential test as the reference. Its headers land in the generation
    #       directory of the target, so the test includes them from there.
    if (COMMAND astra_generate_idl_types)
        set(_astra_idl_ts_probe_idl "${CMAKE_CURRENT_SOURCE_DIR}/test/idl/type_support_probe.idl")
        # The migration fixtures of the IDL path: the same .idl files the runtime is
        # expected to carry (docs/08-type-model.md), not a test only copy.
        set(_astra_idl_ts_example_idls
            "${CMAKE_CURRENT_SOURCE_DIR}/../examples/idl/status.idl"
            "${CMAKE_CURRENT_SOURCE_DIR}/../examples/idl/vehicle_state.idl")

        astra_add_test(MODULE astra_typesupport NAME idl_type_support
            SOURCES test/test_idl_type_support.cc)
        astra_generate_idl_types(TARGET astra_typesupport_idl_type_support_test
            IDLS "${_astra_idl_ts_probe_idl}")

        # This one includes both headers in a single translation unit, which the rename of
        # the erased class to TypeSupportHandle made possible (docs/03-decisions.md D23,
        # docs/design/astra_typesupport.md §9.1). It needs the generated type AND the ops
        # table of the same type, so it also asks for TYPE_SUPPORT_BRIDGE.
        astra_add_test(MODULE astra_typesupport NAME type_support_handle_tu
            SOURCES test/test_type_support_handle_tu.cc)
        astra_generate_idl_types(TARGET astra_typesupport_type_support_handle_tu_test
            IDLS "${_astra_ts_test_idl}" TYPE_SUPPORT_BRIDGE)

        if (TARGET cyclone_dds::idlc AND TARGET cyclone_dds::ddsc)
            # astra_generate_idl_types() compiles the idlc -l c output of the same .idl files
            # into the test target and puts its headers on the include path, which is
            # exactly the C side this differential test compares against.
            astra_add_test(MODULE astra_typesupport NAME idl_type_support_cyclone
                SOURCES test/test_idl_type_support_cyclone.cc
                DEPS cyclone_dds::ddsc)
            astra_generate_idl_types(TARGET astra_typesupport_idl_type_support_cyclone_test
                IDLS "${_astra_idl_ts_probe_idl}" ${_astra_idl_ts_example_idls})
        else ()
            message(STATUS
                "astra_typesupport: no cyclone_dds::idlc/libddsc in this build, so the IDL/Cyclone "
                "differential test is not registered (add astra_cyclonedds to ASTRA_ONLY)")
        endif ()
    else ()
        message(STATUS
            "astra_typesupport: astra_generate_idl_types is not available, so the IDL type support "
            "tests are not registered (add astra_idl to ASTRA_ONLY)")
    endif ()
endif ()