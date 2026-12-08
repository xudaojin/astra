# astra_rclcpp: the C++ client layer (Node / Publisher<T> / Subscription<T> /
# Timer / Executor / CallbackGroup) on top of the astra_rcl C ABI, including the
# in-process zero-copy fast path and the node graph heartbeat every node
# broadcasts (idl/graph.idl, docs/design/astra_rclcpp.md §3.10).
#
# Dependencies: astra_rcl (the runtime, never DDS directly), astra_typesupport
# (TypeSupportPtr is part of the public API), astra_clock (timers take a Clock),
# astra_logging (Node::get_logger() is public API and ALOG* is the only logging
# interface of the tree, so the dependency is PUBLIC; callback exceptions, lifecycle
# diagnostics and the documented node logging all use it)
# No third party runtime: type_support_of<T>() resolves generated IDL types only
# (docs/03-decisions.md D22).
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
if (NOT COMMAND astra_generate_idl_types)
    message(FATAL_ERROR "astra_rclcpp: astra_generate_idl_types is missing; astra_idl must be "
        "configured before astra_rclcpp")
endif ()

astra_add_module(NAME astra_rclcpp
    SOURCES
    src/exceptions.cc
    src/qos.cc
    src/type_support.cc
    src/shutdown_state.cc
    src/context.cc
    src/node.cc
    src/graph.cc
    src/graph_heartbeat.cc
    src/graph_query.cc
    src/publisher.cc
    src/subscription.cc
    src/serialized_subscription.cc
    src/timer.cc
    src/intra_process_manager.cc
    src/executor.cc
    PUBLIC_DEPS
    astra::rcl
    astra::typesupport
    astra::clock
    astra::logging
    PRIVATE_DEPS
    astra::rcutils
    Threads::Threads)

# --- the discovery channel message package (astra.graph.msg) ------------------
#
# The node graph heartbeat needs a message every node can broadcast, so this module
# owns one .idl (docs/design/astra_rclcpp.md §3.10) and generates it through the IDL
# path (docs/07-idl-first-roadmap.md): idl_msgs_gen emits the C++ structs, the
# schema tables and the type registry of docs/09, idlc -l c the DDS descriptors.
#
# The generated translation units join THIS target rather than a message package
# target of their own: the heartbeat is rclcpp's own traffic, and no consumer needs
# the descriptors as a library. The registry is still installed per message package
# (share/astra/types/astra_rclcpp, docs/09 §2), which is what lets a tool decode a
# heartbeat without linking the type (astra_tools §3.2).
#
# TYPE_SUPPORT_BRIDGE: the ADL hook astra_idl_type_support_ops() that
# type_support_of<T>() wraps in a TypeSupportPtr lives in <stem>_type_support.cc;
# without the bridge the heartbeat type is complete but cannot be published
# (docs/design/astra_typesupport.md §9.10).
#
# INSTALL_REGISTRY needs PACKAGE: the registry is one directory per message package,
# never a shared index (docs/09 §2).
astra_generate_idl_types(TARGET astra_rclcpp
    IDLS idl/graph.idl
    PACKAGE astra_rclcpp
    INSTALL_REGISTRY
    REGISTRY_COMPONENT astra_rclcpp
    # The generated graph headers ship with this module, at the path of their type name:
    # <prefix>/include/astra/graph/msg/node_state.hpp (docs/08-type-model.md §3.2).
    INSTALL_HEADERS astra/graph/msg
    HEADER_COMPONENT astra_rclcpp
    TYPE_SUPPORT_BRIDGE)

# The generation directory, on the build tree interface:
# `include/astra/rclcpp/graph.hpp` includes the generated NodeState header, so a consumer
# (astra_tools) reaches it through this module, and the headers are installed like any
# other public header.
set(ASTRA_RCLCPP_IDL_DIR "${CMAKE_CURRENT_BINARY_DIR}/astra_generated_idl/astra_rclcpp")
# The build-tree root of the registry this module installs (the generator writes
# <dir>/types/index.json, i.e. one message package under the root). The astra_tools
# process tests read heartbeats through it, so it is exported instead of respelled.
set(ASTRA_RCLCPP_IDL_REGISTRY_DIR "${ASTRA_RCLCPP_IDL_DIR}"
    CACHE INTERNAL "astra_rclcpp: build-tree type registry root of the graph message package")
# astra_generate_idl_types adds three build-tree entries to the interface: the per type
# headers (installed by INSTALL_HEADERS above, kept below as a BUILD_INTERFACE entry), the
# directory idlc writes the C header into,
# and the include directory of the DDS library. None of the last two belongs on the
# interface of an *installed* package: the generated C++ header forward declares
# dds_topic_descriptor, and the C header is only ever included by the .c file that sits
# next to it. Dropping them also keeps a build path and a build-tree target name out of
# the exported astraTargets.cmake, which is what an installed consumer reads.
get_target_property(_astra_rclcpp_includes astra_rclcpp INTERFACE_INCLUDE_DIRECTORIES)
list(FILTER _astra_rclcpp_includes EXCLUDE REGEX "astra_generated_idl/astra_rclcpp")
list(FILTER _astra_rclcpp_includes EXCLUDE REGEX "TARGET_PROPERTY:cyclone_dds")
# An installed consumer needs no extra include directory for the generated headers: they
# are installed below <prefix>/include, which is already on this module's interface.
set_property(TARGET astra_rclcpp PROPERTY INTERFACE_INCLUDE_DIRECTORIES
    ${_astra_rclcpp_includes}
    "$<BUILD_INTERFACE:${ASTRA_RCLCPP_IDL_DIR}>")
# SYSTEM is a flag on an include directory, so the generator's DDS include directory is
# recorded in this list as well. This module has no system include directory of its own, so
# the list is cleared instead of filtered.
set_property(TARGET astra_rclcpp PROPERTY INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "")
# The descriptor half of a generated IDL type is data plus marshalling ops compiled into
# this library, and libastra_rclcpp.so links the DDS runtime itself. What a consumer
# includes needs neither (the generated C++ header forward declares dds_topic_descriptor),
# so the dependency stays out of the interface: the module keeps the middleware out of its
# public API (§1.3) and an installed astraTargets.cmake names no DDS target, which is what
# a prefix that does not ship the vendored stack can satisfy.
get_target_property(_astra_rclcpp_link_interfaces astra_rclcpp INTERFACE_LINK_LIBRARIES)
if (_astra_rclcpp_link_interfaces)
    list(FILTER _astra_rclcpp_link_interfaces EXCLUDE REGEX "cyclone_dds")
    set_property(TARGET astra_rclcpp PROPERTY INTERFACE_LINK_LIBRARIES
        ${_astra_rclcpp_link_interfaces})
endif ()

if (ASTRA_ENABLE_INTRAPROCESS)
    target_compile_definitions(astra_rclcpp PRIVATE ASTRA_RCLCPP_ENABLE_INTRAPROCESS=1)
else ()
    target_compile_definitions(astra_rclcpp PRIVATE ASTRA_RCLCPP_ENABLE_INTRAPROCESS=0)
endif ()

astra_add_header_check(MODULE astra_rclcpp)
if (ASTRA_BUILD_TESTS)
    find_package(GTest REQUIRED)

    # --- test messages: a message package, like a product one --------------------
    # SHARED, like the heartbeat package of this module: the generated ops table and the
    # codec instantiation are ordinary exported symbols, so one library serves every test
    # target and the eight generation runs become one. TYPE_SUPPORT_BRIDGE adds
    # <stem>_type_support.cc (docs/design/astra_typesupport.md §9.10); astra::typesupport
    # is PUBLIC because the generated headers include astra/idl/idl_type_descriptor.hpp.
    add_library(astra_rclcpp_test_messages SHARED)
    astra_target_defaults(astra_rclcpp_test_messages)
    astra_generate_idl_types(TARGET astra_rclcpp_test_messages
        IDLS "${CMAKE_CURRENT_SOURCE_DIR}/test/idl/rclcpp_test.idl" TYPE_SUPPORT_BRIDGE)
    target_link_libraries(astra_rclcpp_test_messages PUBLIC astra::typesupport)

    # --- the second message package: the ADL and the "unknown type" shapes -------
    # Two types nothing resolves on its own: test/test_type_support.cc writes the
    # astra_msg_type_support() hook of HandHooked and the null answer of NotRegistered
    # by hand, which is what docs/design/astra_rclcpp.md §3.9 lets an application do
    # for a type astra_idl did not generate. The generated ops table of HandHooked is
    # what that hand written hook forwards to.
    add_library(astra_rclcpp_test_adl_messages STATIC)
    astra_target_defaults(astra_rclcpp_test_adl_messages)
    set_target_properties(astra_rclcpp_test_adl_messages PROPERTIES POSITION_INDEPENDENT_CODE ON)
    astra_generate_idl_types(TARGET astra_rclcpp_test_adl_messages
        IDLS "${CMAKE_CURRENT_SOURCE_DIR}/test/idl/adl_only.idl" TYPE_SUPPORT_BRIDGE)
    target_link_libraries(astra_rclcpp_test_adl_messages PUBLIC astra::typesupport)

    if (TARGET astra_rmw_cyclonedds_cpp)
        set(_astra_rclcpp_cyclone_path "$<TARGET_FILE:astra_rmw_cyclonedds_cpp>")
        set(_astra_rclcpp_backend_dir "$<TARGET_FILE_DIR:astra_rmw_cyclonedds_cpp>")
    else ()
        set(_astra_rclcpp_cyclone_path "astra_rmw_cyclonedds_cpp-not-in-this-build")
        set(_astra_rclcpp_backend_dir "")
    endif ()

    foreach (_astra_rclcpp_test intra_process type_support executor callback_group timer lifecycle e2e logging derived_node
            graph)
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

    # The heartbeat case asserts the pid the producer reports, which is
    # astra_rcutils_get_pid(); astra::rcutils is a private dependency of this module,
    # so the test has to link it itself.
    target_link_libraries(astra_rclcpp_graph_test PRIVATE astra::rcutils)

    # --- the IDL path (docs/design/astra_rclcpp.md §3.9) ------------------------
    #
    # Publisher<T> and Subscription<T> of a type astra_idl generated. TYPE_SUPPORT_BRIDGE
    # adds the one translation unit of the target that instantiates the XCDR1 codec and
    # defines the TypeSupportOps table, which is what type_support_of<T>() wraps in a
    # TypeSupportPtr; without it the generated types are complete but cannot be published.
    #
    # The cross process case needs a second program: idl_status_peer.cc is a peer that
    # either publishes or receives one sample of aos.status.msg.DeviceInfo, and the test
    # spawns it -- one process per role, so the two halves really are separate DDS
    # participants in separate address spaces.
    if (COMMAND astra_generate_idl_types AND TARGET astra::typesupport)
        set(_astra_rclcpp_idl_status_idl "${CMAKE_CURRENT_SOURCE_DIR}/../examples/idl/status.idl")
        if (NOT EXISTS "${_astra_rclcpp_idl_status_idl}")
            message(FATAL_ERROR "astra_rclcpp: ${_astra_rclcpp_idl_status_idl} is missing; the IDL "
                "tests generate from the migration fixture of docs/08-type-model.md")
        endif ()

        add_executable(astra_rclcpp_idl_status_peer test/idl_status_peer.cc)
        astra_target_defaults(astra_rclcpp_idl_status_peer)
        target_link_libraries(astra_rclcpp_idl_status_peer PRIVATE astra::rclcpp)
        astra_generate_idl_types(TARGET astra_rclcpp_idl_status_peer
            IDLS "${_astra_rclcpp_idl_status_idl}" TYPE_SUPPORT_BRIDGE)

        astra_add_test(MODULE astra_rclcpp NAME idl_types
            SOURCES test/test_idl_types.cc
            DEPS astra_rclcpp_test_messages)
        astra_generate_idl_types(TARGET astra_rclcpp_idl_types_test
            IDLS "${_astra_rclcpp_idl_status_idl}" TYPE_SUPPORT_BRIDGE)
        target_include_directories(astra_rclcpp_idl_types_test PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/test")
        target_compile_definitions(astra_rclcpp_idl_types_test PRIVATE
            ASTRA_RCLCPP_IDL_PEER="$<TARGET_FILE:astra_rclcpp_idl_status_peer>"
            # rclcpp_test_support.hpp carries the backend path of every rclcpp test; the
            # IDL case reuses that fixture (MakeContext/WaitFor and the transport budget).
            ASTRA_RCLCPP_CYCLONEDDS_PLUGIN_PATH="${_astra_rclcpp_cyclone_path}")
        set_tests_properties(astra_rclcpp.idl_types PROPERTIES TIMEOUT 180)
        add_dependencies(astra_rclcpp_idl_types_test astra_rclcpp_idl_status_peer)
        if (TARGET astra_rmw_cyclonedds_cpp)
            # The backend plugin is resolved at run time from the binary own location, so
            # both programs need it built.
            add_dependencies(astra_rclcpp_idl_types_test astra_rmw_cyclonedds_cpp)
            add_dependencies(astra_rclcpp_idl_status_peer astra_rmw_cyclonedds_cpp)
        endif ()
    else ()
        message(STATUS
            "astra_rclcpp: astra_generate_idl_types/astra::typesupport is not available, so the IDL "
            "type tests are not registered (add astra_idl and astra_typesupport to ASTRA_ONLY)")
    endif ()
endif ()
