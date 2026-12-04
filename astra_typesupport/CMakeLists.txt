# astra_typesupport: runtime identity of a message (type name + schema hash) and
# its byte conversion.
#
# Only Astra dependency: astra::rcutils (thread local error state). Third party:
# the protobuf runtime, which is part of the public interface because
# protobuf_type_support.hpp instantiates google::protobuf::Message. No DDS, no
# rcl/rmw/rclcpp, no logging, no clock.

if (NOT COMMAND astra_find_protobuf)
    include(astra_protobuf)
endif ()
astra_find_protobuf()

find_package(Threads REQUIRED)

astra_add_module(NAME astra_typesupport
    SOURCES
    src/type_support.cc
    src/type_registry.cc
    PUBLIC_DEPS
    astra::rcutils
    Threads::Threads)

# protobuf is part of the public interface (protobuf_type_support.hpp instantiates
# google::protobuf::Message), but the installed interface must not name
# astra::protobuf: astra_find_protobuf() creates it as an INTERFACE target that is
# not part of the astraTargets export set, and install(EXPORT) rejects a target
# that references it. Link the resolved paths instead; astra::protobuf is still
# used for the test-only targets below.
target_include_directories(astra_typesupport SYSTEM PUBLIC "${ASTRA_PROTOBUF_INCLUDE_DIR}")
target_link_libraries(astra_typesupport PUBLIC "${ASTRA_PROTOBUF_LIBRARY}")

astra_add_header_check(MODULE astra_typesupport)

if (ASTRA_BUILD_TESTS)
    # Test-only messages, produced by real protoc runs: the tests then exercise the
    # same code shape astra_idl emits, and the handwritten generated sample can be
    # compiled against a real generated header.
    set(_astra_ts_proto_dir "${CMAKE_CURRENT_SOURCE_DIR}/test/proto")
    set(_astra_ts_generated_dir "${CMAKE_CURRENT_BINARY_DIR}/generated")
    file(MAKE_DIRECTORY "${_astra_ts_generated_dir}")

    add_custom_command(
        OUTPUT
        "${_astra_ts_generated_dir}/vehicle_state.pb.cc"
        "${_astra_ts_generated_dir}/vehicle_state.pb.h"
        COMMAND ${ASTRA_PROTOC_EXECUTABLE}
        "--proto_path=${_astra_ts_proto_dir}"
        "--cpp_out=${_astra_ts_generated_dir}"
        vehicle_state.proto
        DEPENDS "${_astra_ts_proto_dir}/vehicle_state.proto"
        COMMENT "protoc: astra_typesupport test messages"
        VERBATIM)

    # Generated code is third party input: it is built with the default flags so
    # the module's zero warning contract only covers code this module owns.
    add_library(astra_typesupport_test_messages STATIC
        "${_astra_ts_generated_dir}/vehicle_state.pb.cc")
    target_include_directories(astra_typesupport_test_messages PUBLIC
        "${_astra_ts_generated_dir}")
    target_link_libraries(astra_typesupport_test_messages PUBLIC astra::protobuf)
    set_target_properties(astra_typesupport_test_messages PROPERTIES
        POSITION_INDEPENDENT_CODE ON)

    astra_add_test(MODULE astra_typesupport NAME type_support
        SOURCES test/test_type_support.cc)

    astra_add_test(MODULE astra_typesupport NAME protobuf_type_support
        SOURCES test/test_protobuf_type_support.cc
        DEPS astra_typesupport_test_messages)

    astra_add_test(MODULE astra_typesupport NAME message_deleter
        SOURCES test/test_message_deleter.cc
        DEPS astra_typesupport_test_messages)

    astra_add_test(MODULE astra_typesupport NAME type_registry
        SOURCES test/test_type_registry.cc DEPS Threads::Threads)

    # The sample and its test must stay in one binary: the registration under test
    # happens in the sample's static initializer.
    astra_add_test(MODULE astra_typesupport NAME generated_sample
        SOURCES
        test/test_generated_sample.cc
        test/handwritten_generated_sample.cc
        DEPS astra_typesupport_test_messages)

    # A deadlocked shared_mutex must fail instead of hanging the run.
    set_tests_properties(astra_typesupport.type_registry PROPERTIES TIMEOUT 120)
endif ()
