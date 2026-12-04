# astra_idl: build time .proto -> (protoc message classes + Astra type metadata).
#
# Deliverables: the astra_gen executable, the astra_generate_messages() CMake
# function and a small library holding the generator core (hashing, code
# rendering, file writing) that the executable and the tests share.

include(astra_protobuf)
astra_find_protobuf()

# The protobuf dependency is PRIVATE: the only installed header
# (include/astra/idl/generator.hpp) is protobuf free, so consumers never include
# protobuf headers through this module. For a static library CMake still records
# a private dependency in the exported interface as $<LINK_ONLY:astra::protobuf>,
# so an installed consumer that links astra::idl alone gets the protobuf library
# on its link line without naming it.
astra_add_module(NAME astra_idl
    SOURCES
    src/sha256.cc
    src/schema_hash.cc
    src/codegen.cc
    src/generate.cc
    PRIVATE_DEPS
    astra::protobuf)

# astra_gen needs nothing but the module library: protobuf arrives through the
# LINK_ONLY entry above, which is exactly the propagation a consumer relies on.
add_executable(astra_gen src/astra_gen.cc)
astra_target_defaults(astra_gen)
target_link_libraries(astra_gen PRIVATE astra::idl)

# astra_gen lives in bin/ while the module libraries default to bin/../lib: give
# the installed binary an RPATH so "install then run" works without
# LD_LIBRARY_PATH (only relevant when modules are built SHARED, the default).
if (IS_ABSOLUTE "${CMAKE_INSTALL_LIBDIR}")
    set(_astra_idl_install_rpath "${CMAKE_INSTALL_LIBDIR}")
else ()
    set(_astra_idl_install_rpath "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}")
endif ()
set_target_properties(astra_gen PROPERTIES INSTALL_RPATH "${_astra_idl_install_rpath}")

install(TARGETS astra_gen RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES cmake/astra_generate_messages.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/astra)

astra_add_header_check(MODULE astra_idl)

# The top level build adds astra_idl/cmake to CMAKE_MODULE_PATH; including the
# file by path keeps the module usable stand-alone as well.
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/astra_generate_messages.cmake)

if (ASTRA_BUILD_TESTS)
    find_package(GTest REQUIRED)

    # test_schema_hash / test_generate include protobuf headers directly, so they
    # name astra::protobuf themselves; test_sha256 / test_gen_cli do not and rely on
    # the LINK_ONLY propagation of astra::idl, which keeps that propagation covered.
    astra_add_test(MODULE astra_idl NAME sha256 SOURCES test/test_sha256.cc)
    astra_add_test(MODULE astra_idl NAME schema_hash
        SOURCES test/test_schema_hash.cc DEPS astra::protobuf)
    astra_add_test(MODULE astra_idl NAME generate
        SOURCES test/test_generate.cc DEPS astra::protobuf)
    astra_add_test(MODULE astra_idl NAME gen_cli SOURCES test/test_gen_cli.cc)

    # White box tests include the private headers of src/.
    target_include_directories(astra_idl_sha256_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_include_directories(astra_idl_schema_hash_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_include_directories(astra_idl_generate_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)

    foreach (_astra_idl_test sha256 schema_hash generate gen_cli)
        target_compile_definitions(astra_idl_${_astra_idl_test}_test PRIVATE
            ASTRA_IDL_TEST_PROTOC="${ASTRA_PROTOC_EXECUTABLE}"
            ASTRA_IDL_TEST_PROTO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/test/proto"
            ASTRA_IDL_TEST_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/test/golden"
            ASTRA_IDL_TEST_ASTRA_GEN="$<TARGET_FILE:astra_gen>")
    endforeach ()
    add_dependencies(astra_idl_gen_cli_test astra_gen)

    # Integration test: the generated code against astra::typesupport. This is the
    # only place where astra_idl touches a runtime module, and it is a test only
    # dependency (docs/design/astra_idl.md §7.3).
    #
    # The superbuild configures astra_idl before astra_typesupport (dependency
    # order), so astra::typesupport only exists at the end of the top level
    # directory; the integration test is therefore created from a deferred callback
    # instead of reordering ASTRA_MODULES. Deferred calls run in the top level scope
    # (CMAKE_CURRENT_SOURCE_DIR is the top level there), hence the module directory
    # comes from the astra_gen target and GTest is looked up again for that scope.
    function(astra_idl_add_integration_test)
        if (NOT TARGET astra::typesupport)
            message(STATUS "astra_idl: astra::typesupport is not built, integration test skipped")
            return()
        endif ()
        # SOURCE_DIR is the directory that defined the astra_gen target, i.e. this
        # module (docs: target property SOURCE_DIR = directory of the defining
        # CMakeLists.txt).
        get_target_property(source_dir astra_gen SOURCE_DIR)
        find_package(GTest REQUIRED)
        add_executable(astra_idl_integration_test "${source_dir}/test/test_integration.cc")
        astra_target_defaults(astra_idl_integration_test)
        astra_generate_messages(TARGET astra_idl_integration_test
            PROTOS "${source_dir}/test/proto/vehicle_state.proto"
            "${source_dir}/test/proto/header.proto"
            "${source_dir}/test/proto/no_package.proto"
            INCLUDE_DIRS "${source_dir}/test/proto")
        target_link_libraries(astra_idl_integration_test PRIVATE
            astra::idl astra::typesupport GTest::gtest GTest::gtest_main)
        add_test(NAME astra_idl.integration COMMAND astra_idl_integration_test)
    endfunction()

    if (CMAKE_VERSION VERSION_GREATER_EQUAL 3.19)
        cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL astra_idl_add_integration_test)
    else ()
        message(STATUS "astra_idl: CMake < 3.19, integration test skipped")
    endif ()
endif ()
