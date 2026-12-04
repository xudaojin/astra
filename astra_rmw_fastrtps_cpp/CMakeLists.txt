# astra_rmw_fastrtps_cpp: the Fast DDS implementation of astra_rmw.
#
# Only Astra dependency: astra::rmw. Third party: Fast DDS (2.x "fastrtps" or
# 3.x "fastdds" CMake package) plus the FastCDR it pulls in, and Threads.
# Explicitly not astra_logging (docs/03 D2), not astra_rcl/rclcpp, not
# astra_typesupport and not protobuf (docs/00-system-architecture.md §3).
#
# The envelope type is hand written here (fastddsgen is not available on this
# machine) from the single IDL copy that lives in astra_rmw: no second IDL and no
# checked-in generated file (docs/02-wire-protocol.md §2).
#
# Two configurations must not break the superbuild:
#   - ASTRA_BUILD_FASTRTPS=OFF (the default): skip, declare nothing;
#   - ASTRA_BUILD_FASTRTPS=ON without Fast DDS: FATAL_ERROR, never silence.

find_package(fastdds QUIET)
if (TARGET fastdds::fastdds)
    set(_astra_fastdds_package "fastdds")
    set(_astra_fastdds_target fastdds::fastdds)
else ()
    find_package(fastrtps QUIET)
    if (TARGET fastrtps::fastrtps)
        set(_astra_fastdds_package "fastrtps")
        set(_astra_fastdds_target fastrtps::fastrtps)
    elseif (TARGET fastrtps)
        # Fast DDS 2.14.7 exports the plain target name "fastrtps" (verified against
        # /opt/ros/jazzy/share/fastrtps/cmake/fastrtps-shared-targets.cmake).
        set(_astra_fastdds_package "fastrtps")
        set(_astra_fastdds_target fastrtps)
    else ()
        set(_astra_fastdds_package "")
        set(_astra_fastdds_target "")
    endif ()
endif ()

if (NOT _astra_fastdds_package)
    if (NOT ASTRA_BUILD_FASTRTPS)
        message(STATUS
            "astra: skip astra_rmw_fastrtps_cpp (Fast DDS package not found on the current search "
            "path; set -DCMAKE_PREFIX_PATH=<fastrtps prefix>, e.g. /opt/ros/jazzy)")
        return()
    endif ()
    message(FATAL_ERROR
        "astra_rmw_fastrtps_cpp: ASTRA_BUILD_FASTRTPS=ON but neither the fastdds "
        "(>= 3.0) nor the legacy fastrtps (2.x) CMake package was found. Nothing can be "
        "built without it. Install Fast DDS, put its prefix on CMAKE_PREFIX_PATH "
        "(this machine: -DCMAKE_PREFIX_PATH=/opt/ros/jazzy), or configure with "
        "-DASTRA_BUILD_FASTRTPS=OFF.")
endif ()

if (NOT ASTRA_BUILD_FASTRTPS)
    message(STATUS
        "astra: skip astra_rmw_fastrtps_cpp (Fast DDS package '${_astra_fastdds_package}' "
        "found, but ASTRA_BUILD_FASTRTPS is OFF)")
    return()
endif ()

find_package(Threads REQUIRED)

# Fast DDS's shared library depends on libfastcdr living in the same directory, and
# a build-tree executable's DT_RUNPATH does not apply to dependencies of its
# dependencies (only to its own). Tests therefore get the vendor library directory
# explicitly; without it a test that does not itself reference a FastCDR symbol
# fails to load with "libfastcdr.so.2: cannot open shared object file".
set(_astra_fastdds_lib_dir "")
get_target_property(_astra_fastdds_location ${_astra_fastdds_target} LOCATION)
if (NOT _astra_fastdds_location AND TARGET fastcdr)
    get_target_property(_astra_fastdds_location fastcdr LOCATION)
endif ()
if (_astra_fastdds_location)
    get_filename_component(_astra_fastdds_lib_dir "${_astra_fastdds_location}" DIRECTORY)
endif ()

# --- implementation (static, shared by the plugin and its unit tests) ---------
#
# The plugin is a .so built from these same objects; the unit tests link this
# archive so they can reach the internal headers (wire_message.hpp and friends)
# without exporting them from the plugin ABI.
add_library(astra_rmw_fastrtps_cpp_core STATIC
    src/dds_error.cc
    src/topic_naming.cc
    src/qos_mapping.cc
    src/wire_message.cc
    src/participant_state.cc
    src/watched_entity.cc
    src/guard_condition.cc
    src/publisher.cc
    src/subscription.cc
    src/wait_set.cc
    src/participant.cc
    src/backend.cc)
astra_target_defaults(astra_rmw_fastrtps_cpp_core)
target_include_directories(astra_rmw_fastrtps_cpp_core PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(astra_rmw_fastrtps_cpp_core PUBLIC
    astra::rmw
    ${_astra_fastdds_target}
    Threads::Threads)

# Everything except the three plugin entry points stays inside the .so: a hidden
# default keeps the module's own classes, symbols and RTTI out of the dynamic
# symbol table, so a test binary that links both the .so and the static core can
# never resolve a call to the wrong copy.
set_target_properties(astra_rmw_fastrtps_cpp_core PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)

# --- the plugin --------------------------------------------------------------
astra_add_module(NAME astra_rmw_fastrtps_cpp TYPE SHARED NO_INSTALL_DETAIL
    SOURCES
    src/backend_plugin.cc
    PUBLIC_DEPS
    astra::rmw
    PRIVATE_DEPS
    astra_rmw_fastrtps_cpp_core
    ${_astra_fastdds_target}
    Threads::Threads)

set_target_properties(astra_rmw_fastrtps_cpp PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    OUTPUT_NAME astra_rmw_fastrtps_cpp)

astra_add_header_check(MODULE astra_rmw_fastrtps_cpp)

if (ASTRA_BUILD_TESTS)
    find_package(GTest REQUIRED)

    astra_add_test(MODULE astra_rmw_fastrtps_cpp NAME topic_naming
        SOURCES test/test_topic_naming.cc
        DEPS astra_rmw_fastrtps_cpp_core)

    astra_add_test(MODULE astra_rmw_fastrtps_cpp NAME qos_mapping
        SOURCES test/test_qos_mapping.cc
        DEPS astra_rmw_fastrtps_cpp_core)

    # Byte level CDR parity against the Cyclone DDS serializer needs the generated
    # Cyclone envelope, which only exists when that backend is part of this build.
    # Without it the test still runs the round trip cases and skips the parity
    # cases by name (it never fakes a pass).
    set(_astra_fastrtps_wire_deps astra_rmw_fastrtps_cpp_core)
    set(_astra_fastrtps_wire_defs "")
    if (TARGET astra_rmw_cyclonedds_cpp_wire)
        list(APPEND _astra_fastrtps_wire_deps astra_rmw_cyclonedds_cpp_wire)
        list(APPEND _astra_fastrtps_wire_defs ASTRA_FASTRTPS_HAVE_CYCLONE_WIRE=1)
        message(STATUS
            "astra_rmw_fastrtps_cpp: Cyclone envelope available, CDR byte parity test enabled")
    else ()
        message(STATUS
            "astra_rmw_fastrtps_cpp: Cyclone envelope not built, CDR byte parity cases skip")
    endif ()

    astra_add_test(MODULE astra_rmw_fastrtps_cpp NAME wire_codec
        SOURCES test/test_wire_codec.cc
        DEPS ${_astra_fastrtps_wire_deps})
    if (_astra_fastrtps_wire_defs)
        target_compile_definitions(astra_rmw_fastrtps_cpp_wire_codec_test PRIVATE
            ${_astra_fastrtps_wire_defs})
    endif ()

    astra_add_test(MODULE astra_rmw_fastrtps_cpp NAME lifecycle
        SOURCES test/test_lifecycle.cc
        DEPS astra_rmw_fastrtps_cpp_core)
    # A blocked Wait() must be released by participant destruction; if that ever
    # regresses the case would hang instead of failing, so it needs a timeout of its own.
    set_tests_properties(astra_rmw_fastrtps_cpp.lifecycle PROPERTIES TIMEOUT 60)

    # The whole point of the plugin boundary: the 11 contract cases of astra_rmw, run
    # against the freshly built .so through its exported factory. No file of
    # astra_rmw changes for this.
    astra_add_test(MODULE astra_rmw_fastrtps_cpp NAME backend_contract
        SOURCES test/test_backend_contract.cc
        DEPS astra_rmw_contract_testing)
    add_dependencies(astra_rmw_fastrtps_cpp_backend_contract_test astra_rmw_fastrtps_cpp)
    # The suite blocks in Wait(-1) on purpose: a deadlock must fail, not hang ctest.
    set_tests_properties(astra_rmw_fastrtps_cpp.backend_contract PROPERTIES TIMEOUT 180)

    # The unit tests link the core archive and reach its internal headers; those
    # headers stay out of include/ and out of the plugin ABI.
    foreach (_astra_fd_test_include topic_naming qos_mapping wire_codec lifecycle)
        target_include_directories(astra_rmw_fastrtps_cpp_${_astra_fd_test_include}_test PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/src")
    endforeach ()

    # LoadLibrary() on the .so this build just produced.
    astra_add_test(MODULE astra_rmw_fastrtps_cpp NAME plugin_load
        SOURCES test/test_plugin_load.cc)
    add_dependencies(astra_rmw_fastrtps_cpp_plugin_load_test astra_rmw_fastrtps_cpp)
    target_compile_definitions(astra_rmw_fastrtps_cpp_plugin_load_test PRIVATE
        ASTRA_RMW_FASTRTPS_PLUGIN_PATH="$<TARGET_FILE:astra_rmw_fastrtps_cpp>")

    if (_astra_fastdds_lib_dir)
        foreach (_astra_fd_registered
            topic_naming qos_mapping wire_codec lifecycle backend_contract plugin_load)
            set_tests_properties(astra_rmw_fastrtps_cpp.${_astra_fd_registered} PROPERTIES
                ENVIRONMENT "LD_LIBRARY_PATH=${_astra_fastdds_lib_dir}")
        endforeach ()
    endif ()

    # --- cross backend interop (two processes, both directions) ----------------
    #
    # Four executables rather than two: each links exactly one backend .so, because
    # both export the same three plugin entry points.
    if (TARGET astra::rmw_cyclonedds_cpp)
        foreach (_astra_fd_interop
            cyclone_publisher cyclone_subscriber fastdds_publisher fastdds_subscriber)
            if (_astra_fd_interop MATCHES "^cyclone")
                set(_astra_fd_interop_lib astra::rmw_cyclonedds_cpp)
            else ()
                set(_astra_fd_interop_lib astra::rmw_fastrtps_cpp)
            endif ()
            if (_astra_fd_interop MATCHES "publisher$")
                set(_astra_fd_interop_src test/cross_backend_publisher.cc)
            else ()
                set(_astra_fd_interop_src test/cross_backend_subscriber.cc)
            endif ()
            add_executable(astra_rmw_fastrtps_cpp_interop_${_astra_fd_interop}
                ${_astra_fd_interop_src})
            astra_target_defaults(astra_rmw_fastrtps_cpp_interop_${_astra_fd_interop})
            target_include_directories(astra_rmw_fastrtps_cpp_interop_${_astra_fd_interop} PRIVATE
                ${CMAKE_CURRENT_SOURCE_DIR}/test)
            target_link_libraries(astra_rmw_fastrtps_cpp_interop_${_astra_fd_interop} PRIVATE
                astra::rmw
                ${_astra_fd_interop_lib})
        endforeach ()

        # Cyclone port formula is 7400 + 250 * domain (docs/03 D15); domains 11 and 12
        # stay far from the unit test and contract suite domains.
        add_test(NAME astra_rmw_fastrtps_cpp.interop_cyclone_to_fastdds
            COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/test/run_cross_backend.sh"
            "$<TARGET_FILE:astra_rmw_fastrtps_cpp_interop_cyclone_publisher>"
            "$<TARGET_FILE:astra_rmw_fastrtps_cpp_interop_fastdds_subscriber>"
            "5" "11")
        add_test(NAME astra_rmw_fastrtps_cpp.interop_fastdds_to_cyclone
            COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/test/run_cross_backend.sh"
            "$<TARGET_FILE:astra_rmw_fastrtps_cpp_interop_fastdds_publisher>"
            "$<TARGET_FILE:astra_rmw_fastrtps_cpp_interop_cyclone_subscriber>"
            "5" "12")
        set_tests_properties(
            astra_rmw_fastrtps_cpp.interop_cyclone_to_fastdds
            astra_rmw_fastrtps_cpp.interop_fastdds_to_cyclone
            PROPERTIES TIMEOUT 90)
        if (_astra_fastdds_lib_dir)
            set_tests_properties(
                astra_rmw_fastrtps_cpp.interop_cyclone_to_fastdds
                astra_rmw_fastrtps_cpp.interop_fastdds_to_cyclone
                PROPERTIES ENVIRONMENT "LD_LIBRARY_PATH=${_astra_fastdds_lib_dir}")
        endif ()
    else ()
        message(STATUS
            "astra_rmw_fastrtps_cpp: astra_rmw_cyclonedds_cpp not built, "
            "cross backend interop tests are not registered")
    endif ()
endif ()