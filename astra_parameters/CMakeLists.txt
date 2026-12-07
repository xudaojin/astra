# astra_parameters: node parameter declaration, storage, validation, change
# notification and file loading (`docs/design/astra_parameters.md`).
#
# An optional extension, never a dependency of astra_rcl or astra_rclcpp: the
# server is composed with a node (it does not subclass one) and even works
# without a node for everything except event publication. A node that never
# constructs a ParameterServer is a complete node.
#
# SHARED, not STATIC: astra_rclcpp registers the event TypeSupport in the
# process-wide TypeRegistry, and the generated message library registers it from
# a static initializer (docs/03 D12).

if (NOT COMMAND astra_add_module)
    message(FATAL_ERROR "astra_parameters: include astra_module.cmake first")
endif ()
if (NOT COMMAND astra_generate_idl_types)
    message(FATAL_ERROR
        "astra_parameters: astra_generate_idl_types is missing; astra_idl must be configured first")
endif ()
find_package(Threads REQUIRED)

# --- the parameter-event message package (astra.parameters.v1) ----------------
# Its own target, like every other message package: astra_idl_gen emits the C++ structs,
# the schema tables and the IdlTypeSupportOps table of every type, idlc -l c the DDS
# descriptors (docs/07-idl-first-roadmap.md). TYPE_SUPPORT_BRIDGE adds
# <stem>_type_support.cc, without which the event type could not be published
# (docs/design/astra_typesupport.md §9.10).
add_library(astra_parameters_events SHARED)
# Same short-name rule as astra_add_module (docs/03 D10): in-tree alias and
# installed name are identical, so a consumer never has to learn two spellings.
add_library(astra::parameters_events ALIAS astra_parameters_events)
set_target_properties(astra_parameters_events PROPERTIES EXPORT_NAME parameters_events)
astra_target_defaults(astra_parameters_events)
astra_generate_idl_types(TARGET astra_parameters_events
    IDLS "${CMAKE_CURRENT_SOURCE_DIR}/idl/parameter_events.idl" TYPE_SUPPORT_BRIDGE)
target_link_libraries(astra_parameters_events PUBLIC astra::typesupport)
# The generated headers live in the build tree and are deliberately not
# installed: the message is an implementation detail of this module's event
# publisher. Marking the directory BUILD_INTERFACE keeps an installed
# astraTargets.cmake from pointing a consumer at a path that only exists here, and
# the DDS descriptor dependency is dropped from the interface for the same reason
# astra_rclcpp drops it: the installed package must not name the vendored stack
# (this target is installed, the message package is not).
get_target_property(_astra_parameters_events_includes astra_parameters_events
    INTERFACE_INCLUDE_DIRECTORIES)
list(FILTER _astra_parameters_events_includes EXCLUDE REGEX "astra_generated_idl/astra_parameters_events")
list(FILTER _astra_parameters_events_includes EXCLUDE REGEX "TARGET_PROPERTY:cyclone_dds")
set_property(TARGET astra_parameters_events PROPERTY INTERFACE_INCLUDE_DIRECTORIES
    ${_astra_parameters_events_includes}
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/astra_generated_idl/astra_parameters_events>")
set_target_properties(astra_parameters_events PROPERTIES
    INSTALL_RPATH "\$ORIGIN;\$ORIGIN/../${CMAKE_INSTALL_LIBDIR}")
install(TARGETS astra_parameters_events EXPORT astraTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT astra_parameters
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT astra_parameters
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT astra_parameters)

astra_add_module(NAME astra_parameters
    SOURCES
    src/parameter_value.cc
    src/parameter_server.cc
    src/parameter_file.cc
    PUBLIC_DEPS
    astra::rclcpp
    PRIVATE_DEPS
    astra_parameters_events
    astra::logging
    astra::typesupport
    Threads::Threads)

astra_add_header_check(MODULE astra_parameters)

if (ASTRA_BUILD_TESTS)
    find_package(GTest REQUIRED)

    # A test-only message package with the module-private package name of docs/03
    # D9. It proves an ordinary node keeps working while the parameter module is
    # linked in but not attached.
    add_library(astra_parameters_test_messages SHARED)
    astra_target_defaults(astra_parameters_test_messages)
    astra_generate_idl_types(TARGET astra_parameters_test_messages
        IDLS "${CMAKE_CURRENT_SOURCE_DIR}/test/idl/parameter_test.idl" TYPE_SUPPORT_BRIDGE)
    target_link_libraries(astra_parameters_test_messages PUBLIC astra::typesupport)

    if (TARGET astra_rmw_cyclonedds_cpp)
        set(_astra_parameters_plugin_path "$<TARGET_FILE:astra_rmw_cyclonedds_cpp>")
        set(_astra_parameters_backend_dir "$<TARGET_FILE_DIR:astra_rmw_cyclonedds_cpp>")
    else ()
        set(_astra_parameters_plugin_path "astra_rmw_cyclonedds_cpp-not-in-this-build")
        set(_astra_parameters_backend_dir "")
    endif ()

    set(_astra_parameters_test_tmpdir "${CMAKE_CURRENT_BINARY_DIR}/test_tmp")
    file(MAKE_DIRECTORY "${_astra_parameters_test_tmpdir}")

    # Pure-logic suites: no node, no DDS.
    foreach (_astra_parameters_test value server callbacks file concurrency)
        astra_add_test(MODULE astra_parameters NAME ${_astra_parameters_test}
            SOURCES test/test_parameter_${_astra_parameters_test}.cc)
        target_include_directories(astra_parameters_${_astra_parameters_test}_test PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/test")
        target_compile_definitions(astra_parameters_${_astra_parameters_test}_test PRIVATE
            ASTRA_PARAMETERS_TEST_TMPDIR="${_astra_parameters_test_tmpdir}")
        set_tests_properties(astra_parameters.${_astra_parameters_test} PROPERTIES TIMEOUT 120)
    endforeach ()
    target_link_libraries(astra_parameters_concurrency_test PRIVATE Threads::Threads)

    # Real DDS suites. The listener lives in a second participant, so every sample
    # crosses the transport instead of being delivered in-process.
    astra_add_test(MODULE astra_parameters NAME events
        SOURCES test/test_parameter_events.cc
        DEPS astra_parameters_events)
    astra_add_test(MODULE astra_parameters NAME optional
        SOURCES test/test_parameter_optional.cc
        DEPS astra_parameters_test_messages)
    foreach (_astra_parameters_dds_test events optional)
        target_include_directories(astra_parameters_${_astra_parameters_dds_test}_test PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/test")
        target_compile_definitions(astra_parameters_${_astra_parameters_dds_test}_test PRIVATE
            ASTRA_PARAMETERS_CYCLONEDDS_PLUGIN_PATH="${_astra_parameters_plugin_path}")
        set_tests_properties(astra_parameters.${_astra_parameters_dds_test} PROPERTIES TIMEOUT 180)
        if (TARGET astra_rmw_cyclonedds_cpp)
            add_dependencies(astra_parameters_${_astra_parameters_dds_test}_test astra_rmw_cyclonedds_cpp)
        endif ()
    endforeach ()
endif ()
