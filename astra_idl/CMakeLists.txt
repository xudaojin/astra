# astra_idl: build time generation of C++ types, schema tables and type registries
# from .idl files.
#
#   .idl -> C++ types + runtime schema tables + IdlTypeSupportOps    (idl_msgs_gen)
#        -> the JSON/Python type registry tree                      (same executable)
#
# Deliverables: the idl_msgs_gen executable, the astra_generate_idl_types() CMake
# function and a small library holding the generator core (parsing, code rendering,
# hashing, file writing) that the executable and the tests share.
#
# There is one message definition in this stack (docs/03-decisions.md D22 retired the
# protobuf path), so this module has one generation path and no protobuf dependency:
# include/astra/idl/idl_generator.hpp is dependency free, and the only third party
# build time dependency is the Cyclone IDL AST below.

include(GNUInstallDirs)

# --- Cyclone IDL AST: a build time dependency of the generator ----------------
#
# astra_idl parses .idl with libcycloneddsidl (the AST library idlc itself uses),
# which the vendored Cyclone DDS stack installs into its stage together with the
# idl/ headers. That makes the generator depend on astra_cyclonedds *at build
# time*, and nothing at run time: the generated code carries its own tables.
#
# Resolution order, so that a fresh build directory works as well as an installed
# Cyclone package:
#   1. CycloneDDS::idl already exists (a parent project ran find_package)
#   2. the stage already carries the CycloneDDS package (incremental configure)
#   3. the stage is not built yet: name the library by path. An imported target
#      cannot be used there, because Ninja refuses a link input without a rule and
#      libcycloneddsidl.so only appears when the vendored ExternalProject installs;
#      -L/-l on the link line is not a build input, and add_dependencies() below
#      orders the build.
#
# Point ASTRA_IDL_CYCLONE_STAGE at an installed Cyclone DDS to build without the
# vendored stack.
set(ASTRA_IDL_CYCLONE_STAGE "${CMAKE_BINARY_DIR}/third_party/cyclone" CACHE PATH
    "Cyclone DDS install prefix that carries libcycloneddsidl (the IDL AST)")

if (NOT TARGET CycloneDDS::idl)
    set(_astra_idl_cyclone_config
        "${ASTRA_IDL_CYCLONE_STAGE}/${CMAKE_INSTALL_LIBDIR}/cmake/CycloneDDS/CycloneDDSConfig.cmake")
    if (EXISTS "${_astra_idl_cyclone_config}")
        find_package(CycloneDDS QUIET HINTS "${ASTRA_IDL_CYCLONE_STAGE}")
    endif ()
endif ()

set(_astra_idl_ast_dependency "")
if (TARGET CycloneDDS::idl)
    set(_astra_idl_ast_dependency CycloneDDS::idl)
    message(STATUS "astra_idl: IDL parser from CycloneDDS::idl")
elseif (TARGET cyclone_dds::idlc OR EXISTS "${ASTRA_IDL_CYCLONE_STAGE}/include/idl/processor.h")
    set(_astra_idl_stage_lib "${ASTRA_IDL_CYCLONE_STAGE}/${CMAKE_INSTALL_LIBDIR}")
    add_library(astra_idl_cyclone_ast INTERFACE)
    # SYSTEM: the idl/ headers are a vendored internal API, their warnings are not ours
    # to fix (an imported CycloneDDS::idl contributes them as -isystem by itself).
    target_include_directories(astra_idl_cyclone_ast SYSTEM INTERFACE
        "$<BUILD_INTERFACE:${ASTRA_IDL_CYCLONE_STAGE}/include>")
    target_link_libraries(astra_idl_cyclone_ast INTERFACE
        "$<BUILD_INTERFACE:-L${_astra_idl_stage_lib}>"
        "$<BUILD_INTERFACE:-lcycloneddsidl>"
        # The stage library has no RPATH of its own, so the module (and through it
        # every consumer at load time) finds it through DT_RUNPATH.
        "$<BUILD_INTERFACE:-Wl,-rpath,${_astra_idl_stage_lib}>")
    set(_astra_idl_ast_dependency astra_idl_cyclone_ast)
    message(STATUS "astra_idl: IDL parser from the vendored stage ${ASTRA_IDL_CYCLONE_STAGE}")
else ()
    message(FATAL_ERROR
        "astra_idl: the IDL parser needs the Cyclone IDL AST, which is not available:\n"
        "  CycloneDDS::idl does not exist and ${ASTRA_IDL_CYCLONE_STAGE} carries neither the "
        "CycloneDDS package nor idl/ headers.\n"
        "  Add astra_cyclonedds to ASTRA_ONLY (it builds and installs the vendored stack), or "
        "point -DASTRA_IDL_CYCLONE_STAGE at an installed Cyclone DDS.")
endif ()

astra_add_module(NAME astra_idl
    SOURCES
    src/sha256.cc
    src/idl_frontend.cc
    src/idl_codegen.cc
    src/type_registry.cc
    src/python_codegen.cc
    src/idl_generate.cc
    PRIVATE_DEPS
    ${_astra_idl_ast_dependency})

# The stage library is produced by the vendored ExternalProject, so the build order
# has to say so when astra_cyclonedds is part of this build (case 3 above; the
# imported target of case 1 carries its own ordering).
if (TARGET astra_cyclonedds_vendored)
    add_dependencies(astra_idl astra_cyclonedds_vendored)
endif ()

# idl_msgs_gen only calls into astra::idl (the AST library arrives through the
# LINK_ONLY propagation of the private dependency), so its link line is the module
# and nothing else.
add_executable(idl_msgs_gen src/idl_msgs_gen.cc)
astra_target_defaults(idl_msgs_gen)
target_link_libraries(idl_msgs_gen PRIVATE astra::idl)

# idl_msgs_gen lives in bin/ while the module libraries default to bin/../lib: give
# the installed binary an RPATH so "install then run" works without
# LD_LIBRARY_PATH (only relevant when modules are built SHARED, the default).
if (IS_ABSOLUTE "${CMAKE_INSTALL_LIBDIR}")
    set(_astra_idl_install_rpath "${CMAKE_INSTALL_LIBDIR}")
else ()
    set(_astra_idl_install_rpath "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}")
endif ()
set_target_properties(idl_msgs_gen PROPERTIES INSTALL_RPATH "${_astra_idl_install_rpath}")
install(TARGETS idl_msgs_gen RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT astra_idl)

install(FILES cmake/astra_generate_idl_types.cmake
    DESTINATION ${ASTRA_CMAKE_INSTALL_DIR}
    COMPONENT astra_idl)

astra_add_header_check(MODULE astra_idl)

# The top level build adds astra_idl/cmake to CMAKE_MODULE_PATH; including the
# file by path keeps the module usable stand-alone as well.
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/astra_generate_idl_types.cmake)

if (ASTRA_BUILD_TESTS)
    find_package(GTest REQUIRED)

    astra_add_test(MODULE astra_idl NAME sha256 SOURCES test/test_sha256.cc)

    # White box test: it includes the private header of src/.
    target_include_directories(astra_idl_sha256_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)

    # The IDL generation path (docs/design/astra_idl.md "IDL 生成路径"):
    #   idl_golden    byte for byte comparison with test/golden/idl
    #   idl_frontend  the rejections (file:line) and the #include/module merge
    #   idl_fields    compiles the generated C++ types and schema tables through
    #                 astra_generate_idl_types(), i.e. the CMake contract of the path
    #
    # The migration fixture of the IDL path is the S0 spike input; keeping it where
    # the spike left it avoids a second copy that would drift.
    set(_astra_idl_status_idl "${CMAKE_CURRENT_SOURCE_DIR}/../spike/idl_first/status.idl")
    if (NOT EXISTS "${_astra_idl_status_idl}")
        message(FATAL_ERROR
            "astra_idl: ${_astra_idl_status_idl} is missing; the IDL tests generate from the "
            "S0 spike input listed in docs/design/astra_idl.md")
    endif ()

    # The header path of a type (docs/08-type-model.md §3.2): the rosidl snake_case
    # conversion is pinned by a table, because a wrong conversion still compiles and only
    # shows up as a file name nobody includes.
    astra_add_test(MODULE astra_idl NAME idl_header_name SOURCES test/test_idl_header_name.cc)

    astra_add_test(MODULE astra_idl NAME idl_golden SOURCES test/test_idl_golden.cc)
    astra_add_test(MODULE astra_idl NAME idl_frontend SOURCES test/test_idl_frontend.cc)
    astra_add_test(MODULE astra_idl NAME idl_fields SOURCES test/test_idl_fields.cc)
    foreach (_astra_idl_idl_test idl_golden idl_frontend)
        add_dependencies(astra_idl_${_astra_idl_idl_test}_test idl_msgs_gen)
        target_compile_definitions(astra_idl_${_astra_idl_idl_test}_test PRIVATE
            ASTRA_IDL_TEST_IDL_GEN="$<TARGET_FILE:idl_msgs_gen>"
            ASTRA_IDL_TEST_IDL_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/test/golden/idl"
            ASTRA_IDL_TEST_IDL_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/test/idl"
            ASTRA_IDL_TEST_IDL_STATUS_IDL="${_astra_idl_status_idl}")
    endforeach ()
    # annotated.idl is the member shape fixture (@id, @optional, a fixed size array, an
    # enum as a member and as a sequence element, typedefs): generating it here pins the
    # runtime table of the constructs the status.idl fixture does not carry.
    astra_generate_idl_types(TARGET astra_idl_idl_fields_test
        IDLS "${_astra_idl_status_idl}"
             "${CMAKE_CURRENT_SOURCE_DIR}/test/idl/probe_base.idl"
             "${CMAKE_CURRENT_SOURCE_DIR}/test/idl/probe_main.idl"
             "${CMAKE_CURRENT_SOURCE_DIR}/test/idl/annotated.idl"
        INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/test/idl")

    # The type registry (docs/09-type-registry.md): the CLI is run over the examples'
    # status.idl and over annotated.idl (the enum fixture), and the JSON is compared with
    # the compiled schema table of the very same types -- one TypeModel, two projections,
    # so a change that drifts the JSON away from the C++ table fails here.
    set(_astra_idl_status_example "${CMAKE_CURRENT_SOURCE_DIR}/../examples/idl/status.idl")
    if (NOT EXISTS "${_astra_idl_status_example}")
        message(FATAL_ERROR
            "astra_idl: ${_astra_idl_status_example} is missing; the type registry tests generate "
            "from the examples' status.idl")
    endif ()
    astra_add_test(MODULE astra_idl NAME type_registry SOURCES test/test_type_registry.cc)
    add_dependencies(astra_idl_type_registry_test idl_msgs_gen)
    target_compile_definitions(astra_idl_type_registry_test PRIVATE
        ASTRA_IDL_TEST_IDL_GEN="$<TARGET_FILE:idl_msgs_gen>"
        ASTRA_IDL_TEST_IDL_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/test/idl"
        ASTRA_IDL_TEST_STATUS_EXAMPLE_IDL="${_astra_idl_status_example}")
    astra_generate_idl_types(TARGET astra_idl_type_registry_test IDLS "${_astra_idl_status_example}")
endif ()
