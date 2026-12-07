# astra_rmw_fastrtps_cpp: the Fast DDS implementation of astra_rmw.
#
# Only Astra dependency: astra::rmw. Third party: Fast DDS, which this tree
# vendors (astra_fastdds, docs/design/astra_fastdds.md), plus the FastCDR it pulls
# in and Threads. Explicitly not astra_logging (docs/03 D2), not astra_rcl/rclcpp,
# not astra_typesupport and not protobuf (docs/00-system-architecture.md §3).
#
# The envelope type is hand written here (fastddsgen is not available on this
# machine) from the single IDL copy that lives in astra_rmw: no second IDL and no
# checked-in generated file (docs/02-wire-protocol.md §2).
#
# No ROS dependency: Fast DDS is a target of this build, not a package that has to
# be discovered somewhere on the machine.

# --- dependency discovery ---------------------------------------------------
# Fast DDS is vendored in this repository: astra_fastdds builds it as a nested
# CMake project and hands this tree the interface target fast_dds::fast_dds, so the
# superbuild compiles and links the in-tree stack and needs no installed Fast DDS.
#
# find_package(fast_dds REQUIRED) is the fallback for a build that selects this
# module without astra_fastdds, i.e. against an installed prefix
# (-DASTRA_ONLY=astra_rmw_fastrtps_cpp with CMAKE_PREFIX_PATH pointing at it). It is
# REQUIRED rather than QUIET because the module has no "skip me" mode any more: the
# stack it needs ships with the tree.
if (NOT TARGET fast_dds::fast_dds)
    message(STATUS "astra_rmw_fastrtps_cpp: using the installed Fast DDS (find_package(fast_dds))")
    find_package(fast_dds REQUIRED)
endif ()

# ASTRA_BUILD_FASTRTPS used to gate this module, back when Fast DDS had to be
# installed separately. It is obsolete now that the stack ships with the tree.
# Reading it keeps a build script that still passes it from producing an
# unused-variable warning, and asking for it ON still gets a note.
get_property(_astra_fastdds_legacy_option CACHE ASTRA_BUILD_FASTRTPS PROPERTY VALUE SET)
if (_astra_fastdds_legacy_option AND ASTRA_BUILD_FASTRTPS)
    message(STATUS
        "astra_rmw_fastrtps_cpp: ASTRA_BUILD_FASTRTPS is obsolete (Fast DDS is vendored "
        "by astra_fastdds); the module is built whenever astra_rmw is")
endif ()

find_package(Threads REQUIRED)

# The vendored stack is linked by name (-L <stage>/lib -lfastrtps), not by full
# path, so a test executable carries no rpath for that directory. Its own RPATH
# would not help anyway: a build-tree DT_RUNPATH only covers the executable's own
# dependencies, never their dependencies, and libfastrtps needs libfastcdr from the
# same directory. Tests therefore get the directory through LD_LIBRARY_PATH; an
# installed fast_dds package carries it on its imported targets instead.
set(_astra_fastdds_lib_dir "")
get_property(_astra_fastdds_lib_dir GLOBAL PROPERTY ASTRA_FASTDDS_LIB_DIR)
if (NOT _astra_fastdds_lib_dir)
    foreach (_astra_fastdds_probe fastrtps fastcdr)
        if (TARGET ${_astra_fastdds_probe} AND NOT _astra_fastdds_lib_dir)
            get_target_property(_astra_fastdds_location ${_astra_fastdds_probe} LOCATION)
            if (_astra_fastdds_location)
                get_filename_component(_astra_fastdds_lib_dir "${_astra_fastdds_location}" DIRECTORY)
            endif ()
        endif ()
    endforeach ()
endif ()

# --- implementation (static, shared by the plugin and its unit tests) ---------
#
# The plugin is a .so built from these same objects; the unit tests link this
# archive so they can reach the internal headers (wire_message.hpp and friends)
# without exporting them from the plugin ABI.
add_library(astra_rmw_fastrtps_cpp_core STATIC
    src/dds_error.cc
    src/topic_naming.cc
    src/endpoint_identity.cc
    src/graph_cache.cc
    src/qos_mapping.cc
    src/schema_topic_data_type.cc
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
    fast_dds::fast_dds
    Threads::Threads)

# The typed topic path (detail/schema_topic_data_type.hpp) reads the schema table of an IDL type
# to derive its size bound, so it includes the frozen schema ABI header of astra_idl
# (astra/idl/idl_type_descriptor.hpp, docs/08-type-model.md section 2). That header is header only
# and the descriptor tables it describes are compiled into whatever includes the generated
# headers, so this is an include path and not a link dependency, exactly like astra_typesupport
# treats it: naming astra::idl would put the code generator (protoc, the Cyclone IDL parser) on
# the link line of a runtime module.
set(ASTRA_IDL_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../astra_idl/include" CACHE PATH
    "astra_idl include directory that carries astra/idl/idl_type_descriptor.hpp")
if (NOT EXISTS "${ASTRA_IDL_INCLUDE_DIR}/astra/idl/idl_type_descriptor.hpp")
    message(FATAL_ERROR
        "astra_rmw_fastrtps_cpp: ${ASTRA_IDL_INCLUDE_DIR} does not carry "
        "astra/idl/idl_type_descriptor.hpp. Point -DASTRA_IDL_INCLUDE_DIR at an installed "
        "astra_idl (docs/08-type-model.md section 2 defines that header as the schema ABI).")
endif ()
target_include_directories(astra_rmw_fastrtps_cpp_core PUBLIC
    "$<BUILD_INTERFACE:${ASTRA_IDL_INCLUDE_DIR}>")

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
    fast_dds::fast_dds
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

    # Two participants of one process, one writer, one reader: the transport view the
    # intra-process path of astra_rclcpp depends on (docs/design §3.3.3 #13, §8.7).
    astra_add_test(MODULE astra_rmw_fastrtps_cpp NAME cross_participant
        SOURCES test/test_cross_participant.cc
        DEPS astra_rmw_fastrtps_cpp_core)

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
    foreach (_astra_fd_test_include topic_naming qos_mapping wire_codec lifecycle cross_participant)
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
            topic_naming qos_mapping wire_codec lifecycle cross_participant backend_contract plugin_load)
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

    # --- typed topic (docs/design/astra_rmw_fastrtps_cpp.md "typed topic") ------------
    #
    # The fixture is generated from one .idl at build time, exactly like the IDL tests of
    # astra_typesupport: astra_idl_gen produces the C++ structs and the schema tables the
    # encoder reads, and idlc -l c produces the dds_topic_descriptor_t the Cyclone backend
    # registers for the very same type -- which is what the cross backend typed run needs.
    #
    # Every program below takes its sample type from test/typed_topic_sample.hpp, which
    # selects one of the two fixture shapes: the appendable @optional one (Fast DDS on both
    # sides) or the all @final one (the only shape Cyclone DDS itself writes as XCDR1, so the
    # only shape a cross backend run can carry).
    if (COMMAND astra_generate_idl_types)
        set(_astra_fd_typed_idl "${CMAKE_CURRENT_SOURCE_DIR}/test/idl/typed_topic.idl")
        set(_astra_fd_typed_include "${CMAKE_CURRENT_SOURCE_DIR}/test")

        astra_add_test(MODULE astra_rmw_fastrtps_cpp NAME typed_topic
            SOURCES test/test_typed_topic.cc
            DEPS astra_rmw_fastrtps_cpp_core astra::typesupport)
        astra_generate_idl_types(TARGET astra_rmw_fastrtps_cpp_typed_topic_test
            IDLS "${_astra_fd_typed_idl}")
        set_tests_properties(astra_rmw_fastrtps_cpp.typed_topic PROPERTIES TIMEOUT 180)

        # --- one pair of programs per (backend, fixture) combination ---------------
        #
        # Each pair is the same two sources; only the linked core, the typed entry point it
        # exposes and the fixture shape differ.
        foreach (_astra_fd_typed_program publisher subscriber)
            # Fast DDS on both halves, appendable fixture: a process boundary is what the
            # in-process cases cannot cover.
            add_executable(astra_rmw_fastrtps_cpp_typed_${_astra_fd_typed_program}
                test/cross_process_typed_${_astra_fd_typed_program}.cc)
            astra_target_defaults(astra_rmw_fastrtps_cpp_typed_${_astra_fd_typed_program})
            target_compile_definitions(astra_rmw_fastrtps_cpp_typed_${_astra_fd_typed_program}
                PRIVATE ASTRA_TYPED_TEST_APPENDABLE_SAMPLE=1)
            # The module's headers stay inside the core archive (PRIVATE), so the programs
            # name the directory themselves.
            target_include_directories(astra_rmw_fastrtps_cpp_typed_${_astra_fd_typed_program}
                PRIVATE ${_astra_fd_typed_include} ${CMAKE_CURRENT_SOURCE_DIR}/include)
            target_link_libraries(astra_rmw_fastrtps_cpp_typed_${_astra_fd_typed_program}
                PRIVATE astra_rmw_fastrtps_cpp_core astra::typesupport)
            astra_generate_idl_types(TARGET astra_rmw_fastrtps_cpp_typed_${_astra_fd_typed_program}
                IDLS "${_astra_fd_typed_idl}")

            # Fast DDS over the all @final fixture, the peer of the Cyclone program below.
            add_executable(astra_rmw_fastrtps_cpp_typed_final_${_astra_fd_typed_program}
                test/cross_process_typed_${_astra_fd_typed_program}.cc)
            astra_target_defaults(astra_rmw_fastrtps_cpp_typed_final_${_astra_fd_typed_program})
            target_include_directories(astra_rmw_fastrtps_cpp_typed_final_${_astra_fd_typed_program}
                PRIVATE ${_astra_fd_typed_include} ${CMAKE_CURRENT_SOURCE_DIR}/include)
            target_link_libraries(astra_rmw_fastrtps_cpp_typed_final_${_astra_fd_typed_program}
                PRIVATE astra_rmw_fastrtps_cpp_core astra::typesupport)
            astra_generate_idl_types(
                TARGET astra_rmw_fastrtps_cpp_typed_final_${_astra_fd_typed_program}
                IDLS "${_astra_fd_typed_idl}")
        endforeach ()

        add_test(NAME astra_rmw_fastrtps_cpp.cross_process_typed
            COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/test/run_cross_backend.sh"
            "$<TARGET_FILE:astra_rmw_fastrtps_cpp_typed_publisher>"
            "$<TARGET_FILE:astra_rmw_fastrtps_cpp_typed_subscriber>"
            "5" "96")
        set_tests_properties(astra_rmw_fastrtps_cpp.cross_process_typed PROPERTIES TIMEOUT 120)

        # --- cross backend typed interop -------------------------------------------
        #
        # Cyclone writes and Fast DDS reads, then the other way round: the two directions a
        # typed topic has to survive next to the envelope interop of section 6.3.
        if (TARGET astra_rmw_cyclonedds_cpp_core)
            foreach (_astra_fd_typed_program publisher subscriber)
                add_executable(astra_rmw_fastrtps_cpp_typed_cyclone_${_astra_fd_typed_program}
                    test/cross_process_typed_${_astra_fd_typed_program}.cc)
                astra_target_defaults(astra_rmw_fastrtps_cpp_typed_cyclone_${_astra_fd_typed_program})
                target_compile_definitions(
                    astra_rmw_fastrtps_cpp_typed_cyclone_${_astra_fd_typed_program}
                    PRIVATE ASTRA_TYPED_TEST_CYCLONE=1)
                target_include_directories(
                    astra_rmw_fastrtps_cpp_typed_cyclone_${_astra_fd_typed_program}
                    PRIVATE ${_astra_fd_typed_include}
                    ${CMAKE_CURRENT_SOURCE_DIR}/../astra_rmw_cyclonedds_cpp/include)
                target_link_libraries(astra_rmw_fastrtps_cpp_typed_cyclone_${_astra_fd_typed_program}
                    PRIVATE astra_rmw_cyclonedds_cpp_core astra::typesupport)
                astra_generate_idl_types(
                    TARGET astra_rmw_fastrtps_cpp_typed_cyclone_${_astra_fd_typed_program}
                    IDLS "${_astra_fd_typed_idl}")
            endforeach ()

            add_test(NAME astra_rmw_fastrtps_cpp.interop_typed_cyclone_to_fastdds
                COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/test/run_cross_backend.sh"
                "$<TARGET_FILE:astra_rmw_fastrtps_cpp_typed_cyclone_publisher>"
                "$<TARGET_FILE:astra_rmw_fastrtps_cpp_typed_final_subscriber>"
                "5" "13")
            add_test(NAME astra_rmw_fastrtps_cpp.interop_typed_fastdds_to_cyclone
                COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/test/run_cross_backend.sh"
                "$<TARGET_FILE:astra_rmw_fastrtps_cpp_typed_final_publisher>"
                "$<TARGET_FILE:astra_rmw_fastrtps_cpp_typed_cyclone_subscriber>"
                "5" "14")
            set_tests_properties(
                astra_rmw_fastrtps_cpp.interop_typed_cyclone_to_fastdds
                astra_rmw_fastrtps_cpp.interop_typed_fastdds_to_cyclone
                PROPERTIES TIMEOUT 120)
            if (_astra_fastdds_lib_dir)
                set_tests_properties(
                    astra_rmw_fastrtps_cpp.interop_typed_cyclone_to_fastdds
                    astra_rmw_fastrtps_cpp.interop_typed_fastdds_to_cyclone
                    PROPERTIES ENVIRONMENT "LD_LIBRARY_PATH=${_astra_fastdds_lib_dir}")
            endif ()
        else ()
            message(STATUS
                "astra_rmw_fastrtps_cpp: astra_rmw_cyclonedds_cpp_core not built, "
                "cross backend typed interop tests are not registered")
        endif ()

        if (_astra_fastdds_lib_dir)
            set_tests_properties(
                astra_rmw_fastrtps_cpp.typed_topic
                astra_rmw_fastrtps_cpp.cross_process_typed
                PROPERTIES ENVIRONMENT "LD_LIBRARY_PATH=${_astra_fastdds_lib_dir}")
        endif ()
    else ()
        message(STATUS
            "astra_rmw_fastrtps_cpp: astra_generate_idl_types is not available, so the typed "
            "topic tests are not registered (add astra_idl to ASTRA_ONLY)")
    endif ()
endif ()
