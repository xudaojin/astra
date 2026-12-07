# astra_components: node components with a lifecycle, a process-wide registry and
# dynamic loading of plugin shared libraries.
#
# Dependencies: astra_rclcpp (Node, Publisher, Executor, Context), astra_rcutils
# (the shared-library C API) and, privately, Threads. No DDS/rmw/rcl symbol is
# used here, and astra_rclcpp does not depend on this module: the component
# layer is optional, a plain node program keeps working without it.
#
# SHARED, not STATIC: the component registry and the loaded-library table are
# process-wide singletons. A static copy inside every plugin would give each
# plugin a private registry, so a component registered by the program would be
# invisible to the plugin (docs/03 D12).

if (NOT COMMAND astra_add_module)
    message(FATAL_ERROR "astra_components: include astra_module.cmake first")
endif ()

find_package(Threads REQUIRED)

astra_add_module(NAME astra_components
    SOURCES
    src/exceptions.cc
    src/component.cc
    src/component_registry.cc
    src/component_loader.cc
    src/component_container.cc
    PUBLIC_DEPS
    astra::rclcpp
    astra::rcutils
    PRIVATE_DEPS
    Threads::Threads)

astra_add_header_check(MODULE astra_components)

if (ASTRA_BUILD_TESTS)
    find_package(GTest REQUIRED)
    if (NOT COMMAND astra_generate_idl_types)
        message(FATAL_ERROR "astra_components: astra_generate_idl_types is missing; astra_idl must "
            "be configured before astra_components")
    endif ()

    # --- test messages --------------------------------------------------------
    # SHARED, so the fixture plugin and the test executable reach one ops table and one
    # codec instantiation instead of one copy each: the generated symbols live in this
    # library and both sides link it (docs/design/astra_components.md).
    # TYPE_SUPPORT_BRIDGE adds <stem>_type_support.cc, without which Publisher<T> of the
    # type cannot resolve its TypeSupport (docs/design/astra_typesupport.md §9.10).
    add_library(astra_components_test_messages SHARED)
    astra_target_defaults(astra_components_test_messages)
    astra_generate_idl_types(TARGET astra_components_test_messages
        IDLS "${CMAKE_CURRENT_SOURCE_DIR}/test/idl/components_test.idl" TYPE_SUPPORT_BRIDGE)
    target_link_libraries(astra_components_test_messages PUBLIC astra::typesupport)

    # --- fixture plugins ------------------------------------------------------
    # A plugin is a plain SHARED library that exports the three ABI symbols and
    # registers its components (two of them with ASTRA_REGISTER_COMPONENT).
    add_library(astra_components_test_plugin SHARED test/plugin/components_test_plugin.cc)
    astra_target_defaults(astra_components_test_plugin)
    target_link_libraries(astra_components_test_plugin PRIVATE
        astra::components astra_components_test_messages)

    # Declares all three symbols but reports an incompatible ABI version.
    add_library(astra_components_test_bad_abi_plugin SHARED test/plugin/bad_abi_plugin.cc)
    astra_target_defaults(astra_components_test_bad_abi_plugin)
    target_link_libraries(astra_components_test_bad_abi_plugin PRIVATE astra::components)

    # Registers its only component exclusively through ASTRA_REGISTER_COMPONENT;
    # the ABI hook is a no-op. Proves the macro performs a real registration.
    add_library(astra_components_test_static_registration_plugin SHARED
        test/plugin/static_registration_plugin.cc)
    astra_target_defaults(astra_components_test_static_registration_plugin)
    target_link_libraries(astra_components_test_static_registration_plugin PRIVATE astra::components)

    # Exports none of the three symbols: the loader must name the first missing one.
    add_library(astra_components_test_missing_symbols_plugin SHARED
        test/plugin/missing_symbols_plugin.cc)
    astra_target_defaults(astra_components_test_missing_symbols_plugin)

    # Registers statically, then lacks the ABI symbol: the load must roll the
    # registration back before the handle is released.
    add_library(astra_components_test_missing_abi_symbol_plugin SHARED
        test/plugin/missing_abi_symbol_plugin.cc)
    astra_target_defaults(astra_components_test_missing_abi_symbol_plugin)
    target_link_libraries(astra_components_test_missing_abi_symbol_plugin PRIVATE astra::components)

    # --- lifecycle and registry (no transport) --------------------------------
    astra_add_test(MODULE astra_components NAME component
        SOURCES test/test_component.cc test/test_registry.cc)

    # --- loader, container, end-to-end ---------------------------------------
    if (TARGET astra_rmw_cyclonedds_cpp)
        set(_astra_components_backend_path "$<TARGET_FILE:astra_rmw_cyclonedds_cpp>")
        set(_astra_components_backend_dir "$<TARGET_FILE_DIR:astra_rmw_cyclonedds_cpp>")
    else ()
        set(_astra_components_backend_path "astra_rmw_cyclonedds_cpp-not-in-this-build")
        set(_astra_components_backend_dir "")
    endif ()

    astra_add_test(MODULE astra_components NAME container
        SOURCES test/test_loader.cc test/test_container.cc
        DEPS astra_components_test_messages)
    target_include_directories(astra_components_container_test PRIVATE test)
    target_compile_definitions(astra_components_container_test PRIVATE
        ASTRA_COMPONENTS_CYCLONEDDS_PLUGIN_PATH="${_astra_components_backend_path}"
        ASTRA_COMPONENTS_TEST_PLUGIN_PATH="$<TARGET_FILE:astra_components_test_plugin>"
        ASTRA_COMPONENTS_TEST_BAD_ABI_PLUGIN_PATH="$<TARGET_FILE:astra_components_test_bad_abi_plugin>"
        ASTRA_COMPONENTS_TEST_MISSING_SYMBOLS_PLUGIN_PATH="$<TARGET_FILE:astra_components_test_missing_symbols_plugin>"
        ASTRA_COMPONENTS_TEST_STATIC_PLUGIN_PATH="$<TARGET_FILE:astra_components_test_static_registration_plugin>"
        ASTRA_COMPONENTS_TEST_MISSING_ABI_SYMBOL_PLUGIN_PATH="$<TARGET_FILE:astra_components_test_missing_abi_symbol_plugin>")
    add_dependencies(astra_components_container_test
        astra_components_test_plugin
        astra_components_test_bad_abi_plugin
        astra_components_test_static_registration_plugin
        astra_components_test_missing_abi_symbol_plugin
        astra_components_test_missing_symbols_plugin)
    set_tests_properties(astra_components.container PROPERTIES TIMEOUT 180)
    if (TARGET astra_rmw_cyclonedds_cpp)
        add_dependencies(astra_components_container_test astra_rmw_cyclonedds_cpp)
    endif ()
endif ()