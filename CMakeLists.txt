cmake_minimum_required(VERSION 3.16)
project(astra VERSION 0.1.0 LANGUAGES C CXX)

list(APPEND CMAKE_MODULE_PATH
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake"
    "${CMAKE_CURRENT_SOURCE_DIR}/astra_idl/cmake")
include(astra_module)

option(ASTRA_BUILD_TESTS "Build unit tests" ON)
option(ASTRA_BUILD_EXAMPLES "Build examples" ON)
option(ASTRA_BUILD_FASTRTPS "Build the Fast DDS backend" OFF)
option(ASTRA_BUILD_TOOLS "Build CLI tools" ON)
option(ASTRA_ENABLE_INTRAPROCESS "Enable intra-process delivery" ON)

# Development helper: restrict the superbuild to a subset plus its dependencies,
# e.g. -DASTRA_ONLY="astra_rcutils;astra_logging". Empty means "build everything".
set(ASTRA_ONLY "" CACHE STRING "Semicolon separated modules to build (empty = all)")

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if (NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
    set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS Debug Release RelWithDebInfo MinSizeRel)
endif ()

include(GNUInstallDirs)
if (ASTRA_BUILD_TESTS)
    enable_testing()
    # Layout rule: src/ holds only .cc, private headers live in include/.../detail/.
    add_test(NAME astra.structure.no_headers_in_src
        COMMAND ${CMAKE_COMMAND} -DASTRA_SOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/check_structure.cmake)
    # Style rule: every C/C++ source starts with the Waytous Apache-2.0 header.
    add_test(NAME astra.style.license_header
        COMMAND ${CMAKE_COMMAND} -DASTRA_SOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/check_license_header.cmake)
endif ()

# Dependency order matters: each module may only depend on the ones above it.
set(ASTRA_MODULES
    astra_rcutils
    astra_rcpputils
    astra_logging
    astra_clock
    astra_idl
    astra_typesupport
    astra_rmw
    astra_rmw_cyclonedds_cpp
    astra_rmw_fastrtps_cpp
    astra_rcl
    astra_rclcpp
    astra_parameters
    astra_components
    astra_tools
    examples
)

foreach (module ${ASTRA_MODULES})
    if (ASTRA_ONLY)
        list(FIND ASTRA_ONLY "${module}" _astra_only_index)
        if (_astra_only_index EQUAL -1)
            continue()
        endif ()
    endif ()
    if (EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${module}/CMakeLists.txt")
        add_subdirectory(${module})
    else ()
        message(STATUS "astra: skip ${module} (not implemented yet)")
    endif ()
endforeach ()

install(EXPORT astraTargets
    FILE astraTargets.cmake
    NAMESPACE astra::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/astra)

# An installed package has to be usable with plain find_package(astra):
# astraConfig.cmake pulls in the imported dependencies (Threads) and the
# message-generation helper, so a consumer needs no Astra-specific boilerplate.
include(CMakePackageConfigHelpers)
configure_package_config_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/cmake/astraConfig.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/astraConfig.cmake
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/astra)
write_basic_package_version_file(
    ${CMAKE_CURRENT_BINARY_DIR}/astraConfigVersion.cmake
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion)
install(FILES
    ${CMAKE_CURRENT_BINARY_DIR}/astraConfig.cmake
    ${CMAKE_CURRENT_BINARY_DIR}/astraConfigVersion.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/astra)
