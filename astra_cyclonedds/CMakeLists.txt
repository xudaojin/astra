# astra_cyclonedds: the Cyclone DDS stack, vendored and maintained in this tree.
#
# Upstream cannot be built through add_subdirectory(): its install(EXPORT) set
# assumes it is the top level project (the psmx_iox2 plugin references ddsc
# outside any export set, and the export of a subproject fails outright), so it
# is configured and built as a *nested CMake project* and installed into a stage
# directory inside the build tree. This module then exposes the stage to the rest
# of Astra under names that are identical in both modes:
#
#   cyclone_dds::cyclone_dds   headers + library      (what an Astra module links)
#   cyclone_dds::ddsc          same library, upstream-compatible name
#   cyclone_dds::idlc          IDL compiler           (build time only)
#
# and installs the whole stage into the Astra prefix, so packaging still needs no
# more than "cmake --install --component astra_cyclonedds". A consumer that does
# not see the in-tree targets (installed tree, or a build where this module was
# not configured) uses find_package(cyclone_dds REQUIRED), see
# cmake/cyclone_dds-config.cmake.

cmake_minimum_required(VERSION 3.16)

include(ExternalProject)
# The stage directory mirrors the install prefix, so the libdir has to be known
# here: the superbuild already did this, a stand-alone configure of this module
# would not.
include(GNUInstallDirs)

set(_astra_cyclone_source "${CMAKE_CURRENT_SOURCE_DIR}/third_party/cyclonedds")
if (NOT EXISTS "${_astra_cyclone_source}/CMakeLists.txt")
    message(FATAL_ERROR
        "astra_cyclonedds: the vendored Cyclone DDS source is missing at\n"
        "  ${_astra_cyclone_source}\n"
        "Re-vendor it with:\n"
        "  git clone --depth 1 --branch 11.0.1"
        " https://github.com/eclipse-cyclonedds/cyclonedds.git"
        " astra_cyclonedds/third_party/cyclonedds\n"
        "  rm -rf astra_cyclonedds/third_party/cyclonedds/.git")
endif ()

# --- the nested project ------------------------------------------------------
set(_astra_cyclone_stage "${CMAKE_BINARY_DIR}/third_party/cyclone")
set(_astra_cyclone_bin "${CMAKE_BINARY_DIR}/third_party/cyclone-build")
set(_astra_cyclone_lib "${_astra_cyclone_stage}/${CMAKE_INSTALL_LIBDIR}")
set(_astra_cyclone_idlc
    "${_astra_cyclone_stage}/${CMAKE_INSTALL_BINDIR}/idlc${CMAKE_EXECUTABLE_SUFFIX}")
set(_astra_cyclone_ddsc
    "${_astra_cyclone_lib}/${CMAKE_SHARED_LIBRARY_PREFIX}ddsc${CMAKE_SHARED_LIBRARY_SUFFIX}")

# Only the C library and the IDL compiler are wanted. Tests, examples, ddsperf,
# security, TLS and LTO are off, and so are both shared-memory integrations
# (iceoryx, iceoryx2): all of them pull in dependencies (iceoryx2, OpenSSL) that
# a middleware core must not force on its consumers, and none of them is packaged.
#
# The build type is forwarded explicitly instead of relying on upstream's default:
# an empty -DCMAKE_BUILD_TYPE would silently produce an unoptimised library.
if (CMAKE_BUILD_TYPE)
    set(_astra_cyclone_build_type "${CMAKE_BUILD_TYPE}")
else ()
    set(_astra_cyclone_build_type "RelWithDebInfo")
endif ()

ExternalProject_Add(astra_cyclonedds_vendored
    SOURCE_DIR "${_astra_cyclone_source}"
    BINARY_DIR "${_astra_cyclone_bin}"
    INSTALL_DIR "${_astra_cyclone_stage}"
    CMAKE_ARGS
    -DCMAKE_BUILD_TYPE=${_astra_cyclone_build_type}
    # INSTALL_DIR is only a placeholder for commands; the prefix has to be passed
    # to the nested configure explicitly or the install step targets /usr/local.
    -DCMAKE_INSTALL_PREFIX=${_astra_cyclone_stage}
    -DCMAKE_INSTALL_LIBDIR=${CMAKE_INSTALL_LIBDIR}
    -DCMAKE_POSITION_INDEPENDENT_CODE=ON
    -DBUILD_SHARED_LIBS=ON
    -DBUILD_IDLC=ON
    -DBUILD_TESTING=OFF
    -DBUILD_EXAMPLES=OFF
    -DBUILD_DDSPERF=OFF
    -DENABLE_SECURITY=OFF
    -DENABLE_SSL=OFF
    -DENABLE_LTO=OFF
    -DENABLE_ICEORYX=OFF
    -DENABLE_ICEORYX2=OFF
    # The two files the nested project produces at *install* time and that this
    # tree links and executes: declaring them keeps the Ninja build graph from
    # reporting "missing and no known rule to make it" and orders the nested
    # install before the first consumer link.
    BUILD_BYPRODUCTS "${_astra_cyclone_ddsc}" "${_astra_cyclone_idlc}"
    # "install into the stage" rather than "build target install": the nested
    # project only has to be configured and built here, and the prefix above is
    # the one this command installs into.
    INSTALL_COMMAND "${CMAKE_COMMAND}" --install "${_astra_cyclone_bin}"
    UPDATE_COMMAND ""
    DOWNLOAD_COMMAND ""
    LOG_CONFIGURE ON
    LOG_BUILD ON
    LOG_INSTALL ON)

# --- in-tree targets ---------------------------------------------------------
# The stage paths only exist once the nested project has installed, so they are
# described as imported targets and the ExternalProject declares the two files
# above as byproducts. Consumers then see an ordinary link dependency.
add_library(cyclone_dds_vendored_ddsc SHARED IMPORTED GLOBAL)
set_target_properties(cyclone_dds_vendored_ddsc PROPERTIES
    IMPORTED_LOCATION "${_astra_cyclone_ddsc}"
    INTERFACE_INCLUDE_DIRECTORIES "${_astra_cyclone_stage}/${CMAKE_INSTALL_INCLUDEDIR}")

add_executable(cyclone_dds_vendored_idlc IMPORTED GLOBAL)
set_target_properties(cyclone_dds_vendored_idlc PROPERTIES
    IMPORTED_LOCATION "${_astra_cyclone_idlc}")

# The Astra-facing name (cyclone_dds::cyclone_dds) and the upstream one
# (cyclone_dds::ddsc) also exist in the installed package, so a consumer never
# has to know whether it links the vendored stack or the packaged one.
add_library(cyclone_dds::ddsc ALIAS cyclone_dds_vendored_ddsc)
add_executable(cyclone_dds::idlc ALIAS cyclone_dds_vendored_idlc)

add_library(cyclone_dds_vendored INTERFACE)
add_library(cyclone_dds::cyclone_dds ALIAS cyclone_dds_vendored)
target_link_libraries(cyclone_dds_vendored INTERFACE cyclone_dds::ddsc)

# The build order is a property of the interface target: CMake propagates the
# target-level dependencies of an INTERFACE library to whoever links it, on link
# edges and on the custom command edges of that target. That is what keeps every
# consumer free of its own add_dependencies(.. astra_cyclonedds_vendored).
add_dependencies(cyclone_dds_vendored astra_cyclonedds_vendored)

# For a consumer that runs the compiler without linking the library, or that
# needs the ordering on one of its own targets: empty when this module is not part
# of the build, so "if (ASTRA_CYCLONEDDS_BUILD_TARGET)" is the same test as "the
# vendored stack is built here".
set(ASTRA_CYCLONEDDS_BUILD_TARGET "astra_cyclonedds_vendored" PARENT_SCOPE)
set(ASTRA_CYCLONEDDS_IDLC "${_astra_cyclone_idlc}" PARENT_SCOPE)

# --- installed package: find_package(cyclone_dds) ----------------------------
# The version comes from the vendored source, so bumping the vendored tag is the
# only edit a Cyclone DDS upgrade needs.
file(STRINGS "${_astra_cyclone_source}/CMakeLists.txt" _astra_cyclone_project
    REGEX "^project\\(CycloneDDS VERSION")
string(REGEX MATCH "[0-9]+\\.[0-9]+\\.[0-9]+" _astra_cyclone_version
    "${_astra_cyclone_project}")
if (NOT _astra_cyclone_version)
    message(FATAL_ERROR
        "astra_cyclonedds: ${_astra_cyclone_source}/CMakeLists.txt no longer "
        "declares project(CycloneDDS VERSION x.y.z); fix the version extraction "
        "in astra_cyclonedds/CMakeLists.txt")
endif ()

include(CMakePackageConfigHelpers)
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/cyclone_dds-config-version.cmake"
    VERSION ${_astra_cyclone_version}
    COMPATIBILITY SameMajorVersion)

set(_astra_cyclone_config
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/cyclone_dds-config.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/cyclone_dds-config-version.cmake")

# Two destinations, on purpose. ${ASTRA_CMAKE_INSTALL_DIR} is where this tree
# keeps its own CMake package files, and ${CMAKE_INSTALL_LIBDIR}/cmake/<name> is
# the location CMake's prefix search looks at for a package that is not named
# "astra" (the <prefix>/share/<name>*/cmake pattern cannot match
# share/astra/cmake). Both copies are the same relocatable file, which is what
# makes CMAKE_PREFIX_PATH=<prefix> alone resolve find_package(cyclone_dds).
install(FILES ${_astra_cyclone_config}
    DESTINATION ${ASTRA_CMAKE_INSTALL_DIR}
    COMPONENT astra_cyclonedds)
install(FILES ${_astra_cyclone_config}
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/cyclone_dds
    COMPONENT astra_cyclonedds)

# The upstream stack itself (headers, libddsc, idlc, its own CycloneDDS CMake
# package and pkg-config file) goes to the prefix root, which is where the
# forwarding config above expects to find it. One component, so one .deb.
# USE_SOURCE_PERMISSIONS is not the default of install(DIRECTORY): without it the
# stage's bin/idlc would land in the prefix as 0644, i.e. not executable.
install(DIRECTORY "${_astra_cyclone_stage}/" DESTINATION .
    COMPONENT astra_cyclonedds USE_SOURCE_PERMISSIONS)

message(STATUS
    "astra_cyclonedds: vendored Cyclone DDS ${_astra_cyclone_version} -> "
    "${_astra_cyclone_stage} (targets cyclone_dds::cyclone_dds, cyclone_dds::idlc)")
