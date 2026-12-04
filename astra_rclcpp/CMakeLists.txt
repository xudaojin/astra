# astra_rclcpp: the C++ client layer (Node / Publisher<T> / Subscription<T> /
# Timer / Executor / CallbackGroup) on top of the astra_rcl C ABI, including the
# in-process zero-copy fast path.
#
# Dependencies: astra_rcl (the runtime, never DDS directly), astra_typesupport
# (TypeSupportPtr is part of the public API), astra_clock (timers take a Clock),
# astra_logging (Node::get_logger() and the ASTRA_* printf macros are public API, so
# the dependency is PUBLIC; callback exceptions and lifecycle diagnostics use it too)
# and protobuf (the generated message type must be a google::protobuf::Message).
#
# SHARED, not STATIC: the in-process delivery registry is a process-wide
# singleton, so a second statically linked copy would deliver to nobody
# (docs/03 D12).

if (NOT COMMAND astra_add_module)
    message(FATAL_ERROR "astra_rclcpp: include astra_module.cmake first")
endif ()

if (NOT DEFINED ASTRA_ENABLE_INTRAPROCESS)
    set(ASTRA_ENABLE_INTRAPROCESS ON)
endif ()

find_package(Threads REQUIRED)
if (NOT COMMAND astra_find_protobuf)
    include(astra_protobuf)
endif ()
astra_find_protobuf()

astra_add_module(NAME astra_rclcpp
    SOURCES
    src/exceptions.cc
    src/qos.cc
    src/type_support.cc
    src/shutdown_state.cc
    src/context.cc
    src/node.cc
    src/logging.cc
    src/publisher.cc
    src/subscription.cc
    src/timer.cc
    src/intra_process_manager.cc
    src/executor.cc
    PUBLIC_DEPS
    astra::rcl
    astra::typesupport
    astra::clock
    astra::logging
    astra::protobuf
    PRIVATE_DEPS
    astra::rcutils
    Threads::Threads)

if (ASTRA_ENABLE_INTRAPROCESS)
    target_compile_definitions(astra_rclcpp PRIVATE ASTRA_RCLCPP_ENABLE_INTRAPROCESS=1)
else ()
    target_compile_definitions(astra_rclcpp PRIVATE ASTRA_RCLCPP_ENABLE_INTRAPROCESS=0)
endif ()

astra_add_header_check(MODULE astra_rclcpp)
if (ASTRA_BUILD_TESTS)
    find_package(GTest REQUIRED)
    if (NOT COMMAND astra_generate_messages)
        message(FATAL_ERROR "astra_rclcpp: astra_generate_messages is missing; astra_idl must be "
            "configured before astra_rclcpp")
    endif ()

    # --- test messages: a message package, like a product one --------------------
    # SHARED, because the generated .astra.cc registers the TypeSupport in the
    # process-wide TypeRegistry from a static initializer: a static archive would
    # only be pulled in for the symbols the test references, and the registration
    # object has none (docs/03 D12).
    add_library(astra_rclcpp_test_messages SHARED)
    astra_target_defaults(astra_rclcpp_test_messages)
    target_link_libraries(astra_rclcpp_test_messages PUBLIC astra::typesupport astra::protobuf)
    astra_generate_messages(TARGET astra_rclcpp_test_messages
        PROTOS test/proto/rclcpp_test.proto)

    # --- a message package WITHOUT Astra metadata -------------------------------
    # Used by the ADL hook test: the only way to its TypeSupport is the overload the
    # test writes by hand, which is the shape astra_idl generates.
    set(_astra_rclcpp_adl_dir "${CMAKE_CURRENT_BINARY_DIR}/adl_generated")
    file(MAKE_DIRECTORY "${_astra_rclcpp_adl_dir}")
    add_custom_command(
        OUTPUT "${_astra_rclcpp_adl_dir}/adl_only.pb.cc" "${_astra_rclcpp_adl_dir}/adl_only.pb.h"
        COMMAND "${ASTRA_PROTOC_EXECUTABLE}"
        "--proto_path=${CMAKE_CURRENT_SOURCE_DIR}/test/proto"
        "--cpp_out=${_astra_rclcpp_adl_dir}"
        adl_only.proto
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/test/proto/adl_only.proto"
        COMMENT "protoc: astra_rclcpp ADL fixture"
        VERBATIM)
    add_library(astra_rclcpp_test_adl_messages STATIC "${_astra_rclcpp_adl_dir}/adl_only.pb.cc")
    target_include_directories(astra_rclcpp_test_adl_messages PUBLIC "${_astra_rclcpp_adl_dir}")
    target_link_libraries(astra_rclcpp_test_adl_messages PUBLIC astra::protobuf)
    set_target_properties(astra_rclcpp_test_adl_messages PROPERTIES POSITION_INDEPENDENT_CODE ON)

    if (TARGET astra_rmw_cyclonedds_cpp)
        set(_astra_rclcpp_cyclone_path "$<TARGET_FILE:astra_rmw_cyclonedds_cpp>")
        set(_astra_rclcpp_backend_dir "$<TARGET_FILE_DIR:astra_rmw_cyclonedds_cpp>")
    else ()
        set(_astra_rclcpp_cyclone_path "astra_rmw_cyclonedds_cpp-not-in-this-build")
        set(_astra_rclcpp_backend_dir "")
    endif ()

    foreach (_astra_rclcpp_test intra_process type_support executor callback_group timer lifecycle e2e logging derived_node)
        astra_add_test(MODULE astra_rclcpp NAME ${_astra_rclcpp_test}
            SOURCES test/test_${_astra_rclcpp_test}.cc
            DEPS astra_rclcpp_test_messages astra_rclcpp_test_adl_messages)
        target_compile_definitions(astra_rclcpp_${_astra_rclcpp_test}_test PRIVATE
            ASTRA_RCLCPP_CYCLONEDDS_PLUGIN_PATH="${_astra_rclcpp_cyclone_path}")
        target_include_directories(astra_rclcpp_${_astra_rclcpp_test}_test PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/test")
        set_tests_properties(astra_rclcpp.${_astra_rclcpp_test} PROPERTIES TIMEOUT 180)
        if (TARGET astra_rmw_cyclonedds_cpp)
            # The backend plugin is located at run time from the binary's own location,
            # so no ASTRA_RMW_LIBRARY_DIR injection is needed (injecting one would mask
            # a regression in that resolution).
            add_dependencies(astra_rclcpp_${_astra_rclcpp_test}_test astra_rmw_cyclonedds_cpp)
        endif ()
    endforeach ()
endif ()
