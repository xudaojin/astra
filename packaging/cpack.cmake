# ==============================================================================
# Copyright 2026 The Waytous Authors. All Rights Reserved.
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
# http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
#
# @author  xudaojin
# @email   xudaojin@waytous.com
# @date    2026-12-10
# ==============================================================================
#
# Debian packaging through CPack/CPackDeb: one .deb per install COMPONENT plus the
# "astra" metapackage.
#
# CPackDeb stages a component with "cmake --install <build> --component <component>"
# under CPACK_PACKAGING_INSTALL_PREFIX, so a package's payload is the install rules of
# its component -- there is no hand maintained file list anywhere. Component names are
# the ones astra_add_module() and astra_common_interfaces_package() pass to
# install(... COMPONENT ...): one per module and ten for the message catalogue
# (docs/05-packaging.md).
#
#   cmake --build <build> --target package      # or: ninja -C <build> package
#
# writes <build>/<package>-<version>-<timestamp>_<codename>_<arch>.deb, e.g.
# astra-rcutils-0.1.0-20261210121145_noble_amd64.deb (the metapackage is astra-...).
# The Debian Version field keeps the valid "<version>-<timestamp>" form; the timestamp
# and the codename live in the file name.
# ==============================================================================

# --- build identity ---------------------------------------------------------
# build.sh passes all three. The defaults keep a plain "ninja package" working: the
# project version, the current UTC time and the codename of this machine.
if (NOT DEFINED BUILD_PACKAGE_VERSION OR BUILD_PACKAGE_VERSION STREQUAL "")
    set(BUILD_PACKAGE_VERSION "${PROJECT_VERSION}")
endif ()
if (NOT DEFINED BUILD_PACKAGE_TIMESTAMP OR BUILD_PACKAGE_TIMESTAMP STREQUAL "")
    string(TIMESTAMP BUILD_PACKAGE_TIMESTAMP "%Y%m%d%H%M%S" UTC)
endif ()
if (NOT DEFINED BUILD_PACKAGE_CODENAME OR BUILD_PACKAGE_CODENAME STREQUAL "")
    execute_process(COMMAND lsb_release -cs
        OUTPUT_VARIABLE _astra_codename OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if (_astra_codename)
        set(BUILD_PACKAGE_CODENAME "${_astra_codename}")
    else ()
        set(BUILD_PACKAGE_CODENAME "unknown")
    endif ()
endif ()
execute_process(COMMAND dpkg --print-architecture
    OUTPUT_VARIABLE BUILD_PACKAGE_ARCH OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if (NOT BUILD_PACKAGE_ARCH)
    message(FATAL_ERROR
        "astra packaging: 'dpkg --print-architecture' failed; the Debian architecture "
        "cannot be guessed (dpkg-dev is required to package).")
endif ()

# Version field and file name are the two identities of a package; both are built from
# the three inputs above, so a fixed timestamp reproduces a release.
set(_astra_package_version "${BUILD_PACKAGE_VERSION}-${BUILD_PACKAGE_TIMESTAMP}")
set(_astra_package_filename_tail
    "${BUILD_PACKAGE_VERSION}-${BUILD_PACKAGE_TIMESTAMP}_${BUILD_PACKAGE_CODENAME}_${BUILD_PACKAGE_ARCH}")

# --- generator settings -----------------------------------------------------
set(CPACK_GENERATOR DEB)
set(CPACK_PACKAGE_NAME astra)
set(CPACK_PACKAGE_VENDOR Waytous)
set(CPACK_PACKAGE_CONTACT xudaojin@waytous.com)
set(CPACK_PACKAGE_VERSION "${_astra_package_version}")
# The .deb mirrors the configured prefix the way a DESTDIR staged install does: the
# payload of astra-rcutils is /opt/astra/lib/libastra_rcutils.so, not lib/....
set(CPACK_PACKAGING_INSTALL_PREFIX "${CMAKE_INSTALL_PREFIX}")
# Packages land in the build directory, next to the build tree (build.sh lists *.deb there).
set(CPACK_PACKAGE_DIRECTORY "${CMAKE_BINARY_DIR}")
set(CPACK_PACKAGE_FILE_NAME "astra-${_astra_package_filename_tail}")

# Debian control fields shared by every package. The per package ones (Package, Depends,
# Description) are set in the loops below.
set(CPACK_DEBIAN_PACKAGE_MAINTAINER "xudaojin <xudaojin@waytous.com>")
set(CPACK_DEBIAN_PACKAGE_SECTION libs)
set(CPACK_DEBIAN_PACKAGE_PRIORITY optional)
set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE "${BUILD_PACKAGE_ARCH}")
# zstd is what a plain "dpkg-deb -b" writes on a current Debian/Ubuntu.
set(CPACK_DEBIAN_COMPRESSION_TYPE zstd)
# ELF dependencies (libc6, libstdc++6, libgcc-s1 and the third party libraries the two
# DDS stacks link) come from dpkg-shlibdeps, i.e. from the payload itself. The Astra
# internal ones cannot: see the dependency table below.
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
# dpkg-shlibdeps runs inside the staged package, so the payload's own library directory
# is a relative search entry. That is what lets it resolve a library of the same package
# that carries no RUNPATH -- the vendored Fast DDS pair (libfastrtps -> libfastcdr) --
# without naming a build tree path.
string(REGEX REPLACE "^/" "" _astra_private_libdir
    "${CPACK_PACKAGING_INSTALL_PREFIX}/${CMAKE_INSTALL_LIBDIR}")
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS_PRIVATE_DIRS "${_astra_private_libdir}")
set(CPACK_DEB_COMPONENT_INSTALL ON)

# --- which components become packages ---------------------------------------
# Every configured module owns exactly one component named after it; the message
# catalogue is the exception: one directory, ten packages, each with its own COMPONENT
# (astra_common_interfaces_package()).
set(_astra_message_components
    astra_builtin_interfaces
    astra_std_msgs
    astra_geometry_msgs
    astra_sensor_msgs
    astra_nav_msgs
    astra_stereo_msgs
    astra_trajectory_msgs
    astra_visualization_msgs
    astra_shape_msgs
    astra_diagnostic_msgs)

set(_astra_module_components "")
foreach (_astra_module IN LISTS ASTRA_CONFIGURED_MODULES)
    if (_astra_module STREQUAL "astra_common_interfaces")
        list(APPEND _astra_module_components ${_astra_message_components})
    elseif (_astra_module STREQUAL "examples")
        # The examples are not a package of their own: their library, generated headers
        # and type registry are installed into astra_idl (examples/CMakeLists.txt).
        continue()
    else ()
        list(APPEND _astra_module_components "${_astra_module}")
    endif ()
endforeach ()

# --- per package Depends and Description ------------------------------------
# astra_package_depends(<component> <astra package>...): the Astra packages this one
# needs at run time. Two things put an entry here and neither is visible to
# dpkg-shlibdeps:
#   * a cross-package link -- an Astra library is unversioned and no Debian package on
#     the build machine owns it, so dpkg-shlibdeps finds the file (through RPATH) but
#     has no package to name it by; it only contributes the system libraries;
#   * a type-level dependency -- a package whose generated headers include the generated
#     headers of another package. A header is compiled against, not linked against, so
#     the ELF files say nothing about it (the message catalogue chain).
function(astra_package_depends component)
    set(ASTRA_PACKAGE_DEPENDS_${component} "${ARGN}" PARENT_SCOPE)
endfunction()

# astra_package_description(<component> <text>): the Debian Description of a package.
function(astra_package_description component)
    set(ASTRA_PACKAGE_DESCRIPTION_${component} "${ARGN}" PARENT_SCOPE)
endfunction()

astra_package_depends(astra_cyclonedds)
astra_package_depends(astra_fastdds)
astra_package_depends(astra_rcutils)
astra_package_depends(astra_rcpputils astra-rcutils)
astra_package_depends(astra_logging astra-rcutils)
astra_package_depends(astra_clock astra-rcutils)
astra_package_depends(astra_idl astra-cyclonedds astra-rcutils)
astra_package_depends(astra_typesupport astra-rcutils)
astra_package_depends(astra_rmw astra-rcutils)
astra_package_depends(astra_rmw_cyclonedds_cpp astra-cyclonedds astra-rmw)
astra_package_depends(astra_rmw_fastrtps_cpp astra-fastdds astra-rmw)
astra_package_depends(astra_rcl astra-clock astra-logging astra-rcutils astra-rmw)
astra_package_depends(astra_rclcpp
    astra-clock astra-logging astra-rcl astra-rcutils astra-typesupport)
# The Python client ships no ELF file at all; astra-tools is a Python program on it.
astra_package_depends(astra_rclpy)
astra_package_depends(astra_parameters
    astra-logging astra-rclcpp astra-rcutils astra-typesupport)
astra_package_depends(astra_components astra-rclcpp astra-rcutils)
astra_package_depends(astra_tools astra-rclpy)

# The type-level chain of the catalogue: builtin_interfaces <- std_msgs <-
# geometry_msgs <- sensor_msgs/nav_msgs, and the five packages that came later hang off
# it. Each row is the .idl include closure of that package, not a guess
# (docs/design/astra_common_interfaces.md section 4).
astra_package_depends(astra_builtin_interfaces astra-rcutils)
astra_package_depends(astra_std_msgs astra-builtin-interfaces astra-rcutils)
astra_package_depends(astra_geometry_msgs
    astra-builtin-interfaces astra-rcutils astra-std-msgs)
astra_package_depends(astra_sensor_msgs
    astra-builtin-interfaces astra-geometry-msgs astra-rcutils astra-std-msgs)
astra_package_depends(astra_nav_msgs
    astra-builtin-interfaces astra-geometry-msgs astra-rcutils astra-std-msgs)
astra_package_depends(astra_stereo_msgs
    astra-builtin-interfaces astra-rcutils astra-sensor-msgs astra-std-msgs)
astra_package_depends(astra_trajectory_msgs
    astra-builtin-interfaces astra-geometry-msgs astra-rcutils astra-std-msgs)
astra_package_depends(astra_visualization_msgs
    astra-builtin-interfaces astra-geometry-msgs astra-rcutils astra-sensor-msgs
    astra-std-msgs)
astra_package_depends(astra_shape_msgs
    astra-builtin-interfaces astra-geometry-msgs astra-rcutils)
astra_package_depends(astra_diagnostic_msgs
    astra-builtin-interfaces astra-rcutils astra-std-msgs)

astra_package_description(astra_cyclonedds
    "Vendored Cyclone DDS (find_package(cyclone_dds))")
astra_package_description(astra_fastdds "Vendored Fast DDS (find_package(fast_dds))")
astra_package_description(astra_rcutils
    "C foundation layer: allocator, error state, strings, files, time")
astra_package_description(astra_rcpputils
    "C++ helpers: scope guard, strings, files, shared library, exceptions")
astra_package_description(astra_logging
    "Logging: level filtering, sinks, asynchronous backend, rotating files")
astra_package_description(astra_clock
    "Time abstraction: system/steady/simulation clocks with jump events")
astra_package_description(astra_idl
    "Build-time code generation: .idl -> types, schema tables and type registry")
astra_package_description(astra_typesupport
    "Runtime type support: registry, schema hash, XCDR1 (de)serialization")
astra_package_description(astra_rmw
    "Communication abstraction: participant/publisher/subscription/QoS/wait set")
astra_package_description(astra_rmw_cyclonedds_cpp
    "Cyclone DDS backend for the Astra RMW interface")
astra_package_description(astra_rmw_fastrtps_cpp
    "Fast DDS backend for the Astra RMW interface")
astra_package_description(astra_rcl
    "C runtime: context/node/publisher/subscription/timer/wait set over RMW")
astra_package_description(astra_rclcpp
    "C++ client API: Node, Publisher<T>, Subscription<T>, executors, intra-process")
astra_package_description(astra_rclpy
    "Python client library (rclpy-shaped API over the astra_rcl C ABI)")
astra_package_description(astra_parameters
    "Node parameter system: declare/get/set, on-set callbacks, events, YAML subset")
astra_package_description(astra_components
    "Component system: registry, dynamic loading, lifecycle, container")
astra_package_description(astra_tools "Command line and diagnostics tools")
astra_package_description(astra_builtin_interfaces
    "Message package: builtin_interfaces/msg Duration and Time (ROS 2 counterpart)")
astra_package_description(astra_std_msgs
    "Message package: the 30 std_msgs/msg messages (ROS 2 counterpart, ten escaped)")
astra_package_description(astra_geometry_msgs
    "Message package: the 33 geometry_msgs/msg messages (ROS 2 counterpart)")
astra_package_description(astra_sensor_msgs
    "Message package: the 27 sensor_msgs/msg messages (ROS 2 counterpart)")
astra_package_description(astra_nav_msgs
    "Message package: the 8 nav_msgs/msg messages (ROS 2 counterpart)")
astra_package_description(astra_stereo_msgs
    "Message package: stereo_msgs/msg DisparityImage (ROS 2 counterpart)")
astra_package_description(astra_trajectory_msgs
    "Message package: the 4 trajectory_msgs/msg messages (ROS 2 counterpart)")
astra_package_description(astra_visualization_msgs
    "Message package: the 12 visualization_msgs/msg messages (ROS 2 counterpart)")
astra_package_description(astra_shape_msgs
    "Message package: the 4 shape_msgs/msg messages (ROS 2 counterpart)")
astra_package_description(astra_diagnostic_msgs
    "Message package: the 3 diagnostic_msgs/msg messages (ROS 2 counterpart)")

# --- one package per module component ---------------------------------------
# CPackDeb uppercases the component name when it looks up its per package variables
# (CPACK_DEBIAN_<COMPONENT>_*), so the variable names below are built from the upper
# case spelling while the file name keeps the dashed package name.
set(_astra_module_packages "")
foreach (_astra_component IN LISTS _astra_module_components)
    string(REPLACE "_" "-" _astra_package "${_astra_component}")
    string(TOUPPER "${_astra_component}" _astra_component_upper)
    list(APPEND _astra_module_packages "${_astra_package}")

    set(CPACK_DEBIAN_${_astra_component_upper}_PACKAGE_NAME "${_astra_package}")
    set(CPACK_DEBIAN_${_astra_component_upper}_FILE_NAME
        "${_astra_package}-${_astra_package_filename_tail}.deb")

    # CPackDeb appends its own dpkg-shlibdeps result to this field, so it is written as
    # a plain comma separated string (a CMake list would leave its ';' separators in
    # control for a package without ELF files).
    set(_astra_depends "${ASTRA_PACKAGE_DEPENDS_${_astra_component}}")
    if (_astra_depends)
        string(REPLACE ";" ", " _astra_depends "${_astra_depends}")
        set(CPACK_DEBIAN_${_astra_component_upper}_PACKAGE_DEPENDS "${_astra_depends}")
    endif ()

    set(_astra_description "${ASTRA_PACKAGE_DESCRIPTION_${_astra_component}}")
    if (NOT _astra_description)
        set(_astra_description "Astra module ${_astra_component}")
    endif ()
    set(CPACK_COMPONENT_${_astra_component_upper}_DESCRIPTION "${_astra_description}")
endforeach ()

# --- the metapackage --------------------------------------------------------
# It carries what turns the module packages into one consumable prefix: the CMake
# package files under share/astra/cmake and the shell entry points of the prefix
# (setup.sh, setup.bash, setup.zsh), both COMPONENT astra in the top level file. It
# depends on every module package and ships no ELF file, so dpkg-shlibdeps has nothing
# to add.
string(REPLACE ";" ", " _astra_meta_depends "${_astra_module_packages}")
set(CPACK_DEBIAN_ASTRA_PACKAGE_NAME "astra")
set(CPACK_DEBIAN_ASTRA_FILE_NAME "astra-${_astra_package_filename_tail}.deb")
set(CPACK_DEBIAN_ASTRA_PACKAGE_DEPENDS "${_astra_meta_depends}")
set(CPACK_COMPONENT_ASTRA_DESCRIPTION
    "Astra middleware (metapackage): installs every Astra module")

set(CPACK_COMPONENTS_ALL ${_astra_module_components} astra)

list(LENGTH CPACK_COMPONENTS_ALL _astra_package_count)
message(STATUS "astra: packaging ${_astra_package_count} .deb (CPack/CPackDeb, version ${_astra_package_version})")

include(CPack)
