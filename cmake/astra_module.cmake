# Shared CMake helpers for every Astra module.
#
# Every module is created through astra_add_module() so that include layout,
# warning flags, C++ standard and install rules cannot drift between modules.

include(CMakeParseArguments)

option(ASTRA_BUILD_SHARED "Build Astra modules as shared libraries" ON)

function(astra_target_defaults target)
    target_compile_features(${target} PUBLIC cxx_std_17)
    set_target_properties(${target} PROPERTIES
        CXX_EXTENSIONS OFF
        POSITION_INDEPENDENT_CODE ON)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
endfunction()

# astra_add_module(NAME astra_foo
#                  SOURCES a.cc b.cc
#                  [PUBLIC_DEPS astra::rcutils]
#                  [PRIVATE_DEPS astra::rcpputils]
#                  [DEFINITIONS ASTRA_SOMETHING=1])
#
# Exports the alias astra::<short name> (astra_rmw_cyclonedds_cpp -> astra::rmw_cyclonedds_cpp).
function(astra_add_module)
    cmake_parse_arguments(ARG "NO_INSTALL_DETAIL" "NAME;TYPE"
        "SOURCES;PUBLIC_DEPS;PRIVATE_DEPS;DEFINITIONS" ${ARGN})

    if (NOT ARG_NAME)
        message(FATAL_ERROR "astra_add_module: NAME is required")
    endif ()
    if (NOT ARG_SOURCES)
        message(FATAL_ERROR "astra_add_module(${ARG_NAME}): SOURCES is required")
    endif ()

    # Shared by default: modules own process-wide registries (logging sinks, type
    # registry, backend registry). A statically linked copy inside every consumer
    # .so gives each one a private registry, so logs and registrations silently
    # split. TYPE overrides are still honoured (plugins use SHARED explicitly).
    if (NOT ARG_TYPE)
        if (ASTRA_BUILD_SHARED)
            set(ARG_TYPE SHARED)
        else ()
            set(ARG_TYPE STATIC)
        endif ()
    endif ()
    add_library(${ARG_NAME} ${ARG_TYPE} ${ARG_SOURCES})
    string(REGEX REPLACE "^astra_" "" _astra_short "${ARG_NAME}")
    add_library(astra::${_astra_short} ALIAS ${ARG_NAME})
    # Aliases are never exported, so the installed export has to carry the short
    # name explicitly; otherwise in-tree code says astra::idl while installed
    # consumers would have to say astra::astra_idl.
    set_target_properties(${ARG_NAME} PROPERTIES EXPORT_NAME ${_astra_short})

    astra_target_defaults(${ARG_NAME})
    target_include_directories(${ARG_NAME}
        PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
        PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src)

    # Installed artefacts must resolve their Astra siblings without LD_LIBRARY_PATH:
    # $ORIGIN covers lib -> lib, $ORIGIN/../<libdir> covers bin -> lib.
    # (Assumes a flat install libdir; a multiarch layout would need its own logic.)
    #
    # BUILD_RPATH is spelled out as well, because leaving it to the generator makes the
    # build tree DT_RUNPATH an accident of the link line: a module that links no in-tree
    # library gets a runpath of separators only (":::"), and cmake_install.cmake bakes a
    # snapshot of that value into OLD_RPATH. A library that was linked before a
    # reconfigure changed its link line then no longer carries the expected runpath and
    # "cmake --install" fails with "file RPATH_CHANGE could not write new RPATH". One
    # fixed $ORIGIN entry keeps the build tree runpath non-empty and deterministic, so
    # the value in the file and the value the install script replaces always agree.
    set_target_properties(${ARG_NAME} PROPERTIES
        BUILD_RPATH "\$ORIGIN;\$ORIGIN/../${CMAKE_INSTALL_LIBDIR}"
        INSTALL_RPATH "\$ORIGIN;\$ORIGIN/../${CMAKE_INSTALL_LIBDIR}")

    if (ARG_DEFINITIONS)
        target_compile_definitions(${ARG_NAME} PRIVATE ${ARG_DEFINITIONS})
    endif ()
    if (ARG_PUBLIC_DEPS)
        target_link_libraries(${ARG_NAME} PUBLIC ${ARG_PUBLIC_DEPS})
    endif ()
    if (ARG_PRIVATE_DEPS)
        target_link_libraries(${ARG_NAME} PRIVATE ${ARG_PRIVATE_DEPS})
    endif ()

    # One install COMPONENT per module: that is what packaging/ uses to build one
    # .deb per module without maintaining file lists by hand.
    # COMPONENT is per artifact group, so it has to be repeated: a trailing one only
    # tags the last group (RUNTIME), which silently left every .so "Unspecified".
    # Remember that the export set has at least one target: an ASTRA_ONLY subset that
    # exports nothing must not reach install(EXPORT) with an empty/unknown set.
    # CACHE INTERNAL, not PARENT_SCOPE: a function parent scope is the module directory,
    # and directory variables do not propagate upwards to the top-level file.
    set(ASTRA_TARGETS_EXPORT_NONEMPTY TRUE CACHE INTERNAL "astra: at least one module exports targets")

    install(TARGETS ${ARG_NAME} EXPORT astraTargets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT ${ARG_NAME}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT ${ARG_NAME}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT ${ARG_NAME})
    # include/astra/<module>/detail/ holds implementation-detail headers. They are
    # installed by default because public template headers include them (a package
    # that ships a header it cannot resolve is broken). Modules whose detail headers
    # nothing public needs -- e.g. DDS backends, whose codec header pulls in a
    # build-generated type -- opt out with NO_INSTALL_DETAIL.
    if (ARG_NO_INSTALL_DETAIL)
        install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
            COMPONENT ${ARG_NAME}
            FILES_MATCHING PATTERN "*.hpp" PATTERN "*.h" PATTERN "detail" EXCLUDE)
    else ()
        # "*.idl" matters: a module whose include/ holds a schema next to its headers
        # (astra_rmw/include/astra/rmw/dds/wire_message.idl) would otherwise leave an
        # empty directory in the package, because install(DIRECTORY) creates the
        # directory before it finds nothing to match. Shipping the schema is the useful
        # half of that fix: it is the source the registry JSON was generated from.
        install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
            COMPONENT ${ARG_NAME}
            FILES_MATCHING PATTERN "*.hpp" PATTERN "*.h" PATTERN "*.idl")
    endif ()
endfunction()

# astra_add_header_check(MODULE astra_foo)
#
# Compiles every public header in its own translation unit, so a header that is
# not self-contained (missing include / missing forward declaration) fails the
# build instead of surfacing in a downstream module.
function(astra_add_header_check)
    cmake_parse_arguments(ARG "" "MODULE" "" ${ARGN})
    if (NOT ASTRA_BUILD_TESTS)
        return()
    endif ()
    if (NOT ARG_MODULE)
        message(FATAL_ERROR "astra_add_header_check: MODULE is required")
    endif ()

    file(GLOB_RECURSE _astra_headers RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/include/*.hpp ${CMAKE_CURRENT_SOURCE_DIR}/include/*.h)
    # detail/ headers are implementation-private and may rely on build-generated
    # headers; self-containment is a contract of the public API only.
    list(FILTER _astra_headers EXCLUDE REGEX "(^|/)detail/")
    if (NOT _astra_headers)
        return()
    endif ()

    string(REGEX REPLACE "^astra_" "" _astra_short "${ARG_MODULE}")
    set(_astra_units)
    set(_astra_index 0)
    foreach (_astra_header ${_astra_headers})
        set(_astra_unit
            "${CMAKE_CURRENT_BINARY_DIR}/header_self_containment/${_astra_index}.cc")
        file(WRITE "${_astra_unit}" "#include \"${_astra_header}\"\n")
        list(APPEND _astra_units "${_astra_unit}")
        math(EXPR _astra_index "${_astra_index} + 1")
    endforeach ()

    add_library(${ARG_MODULE}_header_check OBJECT ${_astra_units})
    astra_target_defaults(${ARG_MODULE}_header_check)
    target_link_libraries(${ARG_MODULE}_header_check PRIVATE astra::${_astra_short})
endfunction()

# astra_add_test(MODULE astra_foo NAME allocator SOURCES test/x_test.cc [DEPS ...])
#
# Registers CTest entry "<module>.<name>"; linking GTest::gtest_main is implied.
function(astra_add_test)
    cmake_parse_arguments(ARG "" "MODULE;NAME" "SOURCES;DEPS" ${ARGN})

    if (NOT ASTRA_BUILD_TESTS)
        return()
    endif ()
    if (NOT ARG_MODULE OR NOT ARG_NAME OR NOT ARG_SOURCES)
        message(FATAL_ERROR "astra_add_test: MODULE, NAME and SOURCES are required")
    endif ()

    find_package(GTest REQUIRED)
    string(REGEX REPLACE "^astra_" "" _astra_short "${ARG_MODULE}")
    set(_astra_exe "${ARG_MODULE}_${ARG_NAME}_test")

    add_executable(${_astra_exe} ${ARG_SOURCES})
    astra_target_defaults(${_astra_exe})
    target_include_directories(${_astra_exe} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(${_astra_exe} PRIVATE
        astra::${_astra_short} GTest::gtest GTest::gtest_main ${ARG_DEPS})
    add_test(NAME ${ARG_MODULE}.${ARG_NAME} COMMAND ${_astra_exe})
endfunction()
