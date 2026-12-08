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

# ROS-like layout: one prefix for the whole stack (headers, libs, bins, CMake
# packages). Override with -DCMAKE_INSTALL_PREFIX=<dir>; packaging uses DESTDIR so
# the .deb owns /opt/astra without needing a writable /opt on the build machine.
if(CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)
    set(CMAKE_INSTALL_PREFIX "/opt/astra" CACHE PATH "Astra installation prefix" FORCE)
endif()

include(GNUInstallDirs)

# The CMake package files live under share/astra/cmake (the ROS convention) so a
# single CMAKE_PREFIX_PATH=/opt/astra resolves find_package(astra).
set(ASTRA_CMAKE_INSTALL_DIR "${CMAKE_INSTALL_DATADIR}/astra/cmake")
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
    astra_cyclonedds
    astra_fastdds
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
    astra_rclpy
    astra_parameters
    astra_components
    astra_tools
    # The ROS 2 common_interfaces catalogue: one module directory, five message packages
    # (builtin_interfaces, std_msgs, geometry_msgs, sensor_msgs, nav_msgs).
    astra_common_interfaces
    examples
)

# Reset the flag so a reconfigure with a smaller ASTRA_ONLY subset cannot keep a stale TRUE.
unset(ASTRA_TARGETS_EXPORT_NONEMPTY CACHE)

# Which modules are actually configured: a test that needs a module's artefacts has
# to skip instead of fail when the module is not in this build.
set(ASTRA_CONFIGURED_MODULES "")

foreach (module ${ASTRA_MODULES})
    if (ASTRA_ONLY)
        list(FIND ASTRA_ONLY "${module}" _astra_only_index)
        if (_astra_only_index EQUAL -1)
            continue()
        endif ()
    endif ()
    if (EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${module}/CMakeLists.txt")
        add_subdirectory(${module})
        list(APPEND ASTRA_CONFIGURED_MODULES "${module}")
    else ()
        message(STATUS "astra: skip ${module} (not implemented yet)")
    endif ()
endforeach ()

# The CMake package files belong to the metapackage: they are what turns the
# individual module packages into one consumable "find_package(astra)".
if(ASTRA_TARGETS_EXPORT_NONEMPTY)
    install(EXPORT astraTargets
        FILE astraTargets.cmake
        NAMESPACE astra::
        DESTINATION ${ASTRA_CMAKE_INSTALL_DIR}
        COMPONENT astra)
else()
    message(STATUS "astra: no module exported a target in this configuration; skipping astraTargets.cmake")
endif()

# An installed package has to be usable with plain find_package(astra):
# astraConfig.cmake pulls in the imported dependencies (Threads) and the
# message-generation helper, so a consumer needs no Astra-specific boilerplate.
include(CMakePackageConfigHelpers)
configure_package_config_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/cmake/astraConfig.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/astraConfig.cmake
    INSTALL_DESTINATION ${ASTRA_CMAKE_INSTALL_DIR})
write_basic_package_version_file(
    ${CMAKE_CURRENT_BINARY_DIR}/astraConfigVersion.cmake
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion)
install(FILES
    ${CMAKE_CURRENT_BINARY_DIR}/astraConfig.cmake
    ${CMAKE_CURRENT_BINARY_DIR}/astraConfigVersion.cmake
    DESTINATION ${ASTRA_CMAKE_INSTALL_DIR}
    COMPONENT astra)

# The shell entry points of the prefix (docs/06-install-layout.md section 5). One
# "source <prefix>/setup.bash" puts the whole installation on PATH, PYTHONPATH,
# LD_LIBRARY_PATH and CMAKE_PREFIX_PATH, the way the ROS 2 prefix setup.bash puts its
# own stack on them. configure_file() bakes in the prefix, so a DESTDIR-staged install
# still names the final install prefix rather than the staging directory.
set(ASTRA_SETUP_PREFIX "${CMAKE_INSTALL_PREFIX}")
set(ASTRA_SETUP_BINDIR "${CMAKE_INSTALL_FULL_BINDIR}")
set(ASTRA_SETUP_LIBDIR "${CMAKE_INSTALL_FULL_LIBDIR}")
set(ASTRA_SETUP_PYTHONPATH "${CMAKE_INSTALL_FULL_DATADIR}/astra/python")
foreach(_astra_setup_template setup.sh setup.bash setup.zsh)
    configure_file(${CMAKE_CURRENT_SOURCE_DIR}/cmake/${_astra_setup_template}.in
        "${CMAKE_CURRENT_BINARY_DIR}/${_astra_setup_template}" @ONLY)
endforeach()
# DESTINATION "." is the prefix root itself; the entry points belong to the
# metapackage, so a user who installs only astra-<module> .debs gets no half-truth.
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/setup.sh"
    "${CMAKE_CURRENT_BINARY_DIR}/setup.bash"
    "${CMAKE_CURRENT_BINARY_DIR}/setup.zsh"
    DESTINATION .
    COMPONENT astra)

# The installed scripts are the product, so astra.installed_setup installs into a
# prefix of its own and sources them there (cmake/check_installed_setup.cmake). The
# command line it checks is bin/astra, whose module defines no target of its own, so
# the module list is what says whether the test has anything to check; a narrow
# ASTRA_ONLY build skips it instead of failing.
if (ASTRA_BUILD_TESTS
        AND "astra_tools" IN_LIST ASTRA_CONFIGURED_MODULES
        AND "astra_rclpy" IN_LIST ASTRA_CONFIGURED_MODULES
        AND TARGET astra_rmw_cyclonedds_cpp)
    add_test(NAME astra.installed_setup
        COMMAND ${CMAKE_COMMAND}
            -DASTRA_SETUP_SOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
            -DASTRA_SETUP_BUILD_DIR=${CMAKE_CURRENT_BINARY_DIR}
            -DASTRA_SETUP_TEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/installed-setup
            "-DASTRA_SETUP_GENERATOR=${CMAKE_GENERATOR}"
            "-DASTRA_SETUP_BUILD_TYPE=${CMAKE_BUILD_TYPE}"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/check_installed_setup.cmake)
    set_tests_properties(astra.installed_setup PROPERTIES TIMEOUT 900)
endif ()

# Convenience: "ninja debs" (or "make debs") runs the packaging script against this
# build tree. The script itself is the authoritative entry point.
add_custom_target(debs
    COMMAND ${CMAKE_COMMAND} -E echo "packaging Astra into distribution/*.deb"
    COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/packaging/build_debs.py
            --build-dir ${CMAKE_CURRENT_BINARY_DIR}
            --version ${PROJECT_VERSION}
            --output-dir ${CMAKE_CURRENT_BINARY_DIR}/distribution
    COMMENT "Building one .deb per module plus the astra metapackage"
    VERBATIM)
