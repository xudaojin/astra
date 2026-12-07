# astra_fastdds: the Fast DDS stack, vendored and maintained in this repo.
#
# Fast DDS cannot be used through add_subdirectory(): its install(EXPORT) set and
# its package config assume it is the top-level project (the same reason
# astra_cyclonedds uses a nested project, docs/06-install-layout.md §2). It is
# therefore built as a nested CMake project at build time, installed into a
# build-tree stage directory, and exposed to the rest of Astra as
#
#   target fast_dds::fast_dds    (interface: headers + libfastrtps/libfastcdr)
#
# while the whole stage is copied into the Astra prefix by "cmake --install
# --component astra_fastdds", so packaging still installs one module per package.
# Consumers outside this tree use find_package(fast_dds REQUIRED) against the
# installed prefix (fast_dds-config.cmake at the bottom of this file).

cmake_minimum_required(VERSION 3.16)

# --- vendored sources -------------------------------------------------------

set(_astra_fd_root "${CMAKE_CURRENT_SOURCE_DIR}")
set(_astra_fd_missing "")
foreach (_astra_fd_name fastcdr foonathan_memory fastdds)
    if (NOT EXISTS "${_astra_fd_root}/third_party/${_astra_fd_name}/CMakeLists.txt")
        list(APPEND _astra_fd_missing ${_astra_fd_name})
    endif ()
endforeach ()
if (_astra_fd_missing)
    message(FATAL_ERROR
        "astra_fastdds: vendored sources missing under astra_fastdds/third_party: "
        "${_astra_fd_missing}. docs/design/astra_fastdds.md §2 records the tags and the "
        "clone commands.")
endif ()

# The version reported by the generated CMake package is the version of the
# vendored Fast DDS itself: read it from the vendored project so a tag bump cannot
# leave fast_dds-config-version.cmake behind.
file(STRINGS "${_astra_fd_root}/third_party/fastdds/CMakeLists.txt" _astra_fd_version_line
    REGEX "^project\\(fastrtps VERSION \"[0-9.]+\"")
string(REGEX REPLACE ".*VERSION \"([0-9.]+)\".*" "\\1" _astra_fd_version "${_astra_fd_version_line}")
if (NOT _astra_fd_version MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$")
    message(FATAL_ERROR "astra_fastdds: cannot read the Fast DDS version from third_party/fastdds/CMakeLists.txt")
endif ()

# --- nested build -----------------------------------------------------------
#
# Three nested projects, one stage directory, built in dependency order:
#   fastcdr -> foonathan_memory -> fastdds
# Fast DDS 2.x needs Fast-CDR 2.2.x, and the shared-memory transport allocates
# through foonathan_memory; both are built here rather than taken from a system
# prefix because the installed libfastrtps must resolve its dependencies from the
# Astra prefix (docs/design/astra_fastdds.md §2).

include(ExternalProject)
include(ProcessorCount)
ProcessorCount(_astra_fd_jobs)
if (NOT _astra_fd_jobs)
    set(_astra_fd_jobs 4)
endif ()

set(_astra_fd_stage "${CMAKE_BINARY_DIR}/third_party/fastdds")
set(_astra_fd_build_root "${CMAKE_BINARY_DIR}/third_party/fastdds-build")
set(_astra_fd_fastcdr_cmake_dir "${_astra_fd_stage}/lib/cmake/fastcdr")
set(_astra_fd_memory_cmake_dir "${_astra_fd_stage}/lib/foonathan_memory/cmake")

set(_astra_fd_common_args
    -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}
    -DCMAKE_INSTALL_PREFIX=${_astra_fd_stage}
    -DCMAKE_POSITION_INDEPENDENT_CODE=ON
    -DCMAKE_C_COMPILER=${CMAKE_C_COMPILER}
    -DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER})

set(_astra_fd_build_command "${CMAKE_COMMAND}" --build <BINARY_DIR> --parallel ${_astra_fd_jobs})
# --strip: the vendored stack is a packaged third-party artifact (RelWithDebInfo
# carries 250 MB of debug info in libfastrtps alone); the nested build tree keeps
# the unstripped copy for debugging.
set(_astra_fd_install_command "${CMAKE_COMMAND}" --install <BINARY_DIR> --strip)

# Fast-CDR: the CDR serializer Fast DDS is built on. Shared, because a shared
# Fast DDS cannot link a static Fast-CDR.
ExternalProject_Add(astra_fastdds_fastcdr
    SOURCE_DIR "${_astra_fd_root}/third_party/fastcdr"
    BINARY_DIR "${_astra_fd_build_root}/fastcdr"
    INSTALL_DIR "${_astra_fd_stage}"
    CMAKE_ARGS ${_astra_fd_common_args}
        -DBUILD_SHARED_LIBS=ON
        -DBUILD_DOCUMENTATION=OFF
        -DCHECK_DOCUMENTATION=OFF
    BUILD_COMMAND ${_astra_fd_build_command}
    INSTALL_COMMAND ${_astra_fd_install_command}
    BUILD_BYPRODUCTS "${_astra_fd_stage}/lib/libfastcdr.so"
    UPDATE_COMMAND ""
    DOWNLOAD_COMMAND ""
    LOG_CONFIGURE ON
    LOG_BUILD ON
    LOG_INSTALL ON)

# foonathan_memory: pool allocators for the shared-memory transport. Built static
# and PIC so the installed tree carries no fourth shared library, and so that a
# consumer's loader never has to resolve it.
ExternalProject_Add(astra_fastdds_foonathan_memory
    SOURCE_DIR "${_astra_fd_root}/third_party/foonathan_memory"
    BINARY_DIR "${_astra_fd_build_root}/foonathan_memory"
    INSTALL_DIR "${_astra_fd_stage}"
    CMAKE_ARGS ${_astra_fd_common_args}
        -DFOONATHAN_MEMORY_BUILD_EXAMPLES=OFF
        -DFOONATHAN_MEMORY_BUILD_TESTS=OFF
        -DFOONATHAN_MEMORY_BUILD_TOOLS=OFF
    BUILD_COMMAND ${_astra_fd_build_command}
    INSTALL_COMMAND ${_astra_fd_install_command}
    BUILD_BYPRODUCTS "${_astra_fd_stage}/lib/libfoonathan_memory-0.7.3.a"
    UPDATE_COMMAND ""
    DOWNLOAD_COMMAND ""
    LOG_CONFIGURE ON
    LOG_BUILD ON
    LOG_INSTALL ON)

# Fast DDS: libraries only. Tests, examples, documentation and the command line
# tools are off; the tree needs the shared library and its headers.
#
# THIRDPARTY=OFF keeps the nested configure from ever touching thirdparty/
# submodules: Fast-CDR and foonathan_memory come from the stage above, Asio,
# TinyXML2, Boost and OpenSSL from the system (all optional except the two).
ExternalProject_Add(astra_fastdds_fastdds
    SOURCE_DIR "${_astra_fd_root}/third_party/fastdds"
    BINARY_DIR "${_astra_fd_build_root}/fastdds"
    INSTALL_DIR "${_astra_fd_stage}"
    DEPENDS astra_fastdds_fastcdr astra_fastdds_foonathan_memory
    CMAKE_ARGS ${_astra_fd_common_args}
        -DBUILD_SHARED_LIBS=ON
        -DBUILD_TESTING=OFF
        -DBUILD_DOCUMENTATION=OFF
        -DCHECK_DOCUMENTATION=OFF
        -DCOMPILE_EXAMPLES=OFF
        -DINSTALL_EXAMPLES=OFF
        -DCOMPILE_TOOLS=OFF
        -DINSTALL_TOOLS=OFF
        -DSECURITY=OFF
        -DTHIRDPARTY=OFF
        -DTHIRDPARTY_UPDATE=OFF
        -DCMAKE_PREFIX_PATH=${_astra_fd_stage}
        -Dfastcdr_DIR=${_astra_fd_fastcdr_cmake_dir}
        -Dfoonathan_memory_DIR=${_astra_fd_memory_cmake_dir}
    BUILD_COMMAND ${_astra_fd_build_command}
    INSTALL_COMMAND ${_astra_fd_install_command}
    BUILD_BYPRODUCTS "${_astra_fd_stage}/lib/libfastrtps.so"
    UPDATE_COMMAND ""
    DOWNLOAD_COMMAND ""
    LOG_CONFIGURE ON
    LOG_BUILD ON
    LOG_INSTALL ON)

# --- the target the rest of Astra links -------------------------------------
#
# Header and library paths are known at configure time although the files only
# appear at build time; every consumer inherits the dependency on the nested
# install, so nothing compiles or links before the stack exists.
add_library(fast_dds_vendored INTERFACE)
add_library(fast_dds::fast_dds ALIAS fast_dds_vendored)
target_include_directories(fast_dds_vendored INTERFACE
    $<BUILD_INTERFACE:${_astra_fd_stage}/include>)
target_link_directories(fast_dds_vendored INTERFACE "${_astra_fd_stage}/lib")
# fastcdr is named explicitly: the Fast DDS public headers expose
# fastcdr::FastBuffer in their signatures, so a consumer that links only
# libfastrtps fails to resolve those symbols.
target_link_libraries(fast_dds_vendored INTERFACE fastrtps fastcdr)
add_dependencies(fast_dds_vendored astra_fastdds_fastdds)

# astra_rmw_fastrtps_cpp builds its test executables against the same interface
# target without a full-path library, so no build-tree rpath points at the stage
# directory; the module reads this property to set LD_LIBRARY_PATH for its tests.
set_property(GLOBAL PROPERTY ASTRA_FASTDDS_LIB_DIR "${_astra_fd_stage}/lib")

# --- installation -----------------------------------------------------------
#
# The nested install already produced a complete, prefix-portable tree (headers,
# libraries, licenses, upstream CMake packages). Copying it verbatim keeps the
# upstream package files working relative to the Astra prefix, and keeps packaging
# to one "cmake --install --component astra_fastdds".
install(DIRECTORY ${_astra_fd_stage}/
    DESTINATION .
    COMPONENT astra_fastdds
    USE_SOURCE_PERMISSIONS)

# --- installed package: find_package(fast_dds) ------------------------------
#
# The nested project installs the upstream package (fastrtps, which in turn needs
# fastcdr and foonathan_memory) in the same prefix. This package only describes it
# under the Astra name: forward the upstream package and add the fast_dds::fast_dds
# alias, so an in-tree consumer and an installed one link the same target name.
#
# Two install locations, one generated file each:
#   ${ASTRA_CMAKE_INSTALL_DIR}        the Astra convention for package files
#   ${CMAKE_INSTALL_LIBDIR}/cmake/fast_dds  where a plain CMAKE_PREFIX_PATH=<prefix>
#                                     makes CMake look for it
# Both are needed: CMake's config-mode search patterns look into
# <prefix>/(lib/<arch>|lib*|share)/<name>*/..., which matches share/astra/cmake for
# package "astra" but not for package "fast_dds" (verified: the probe project in
# §8.4 of docs/design/astra_fastdds.md fails to configure without the second one).
# configure_package_config_file() derives the prefix for each destination, so the
# generated file never hardcodes a directory depth.
if (NOT ASTRA_CMAKE_INSTALL_DIR)
    set(ASTRA_CMAKE_INSTALL_DIR "${CMAKE_INSTALL_DATADIR}/astra/cmake")
endif ()
include(CMakePackageConfigHelpers)

foreach (_astra_fd_package_dir "${ASTRA_CMAKE_INSTALL_DIR}" "${CMAKE_INSTALL_LIBDIR}/cmake/fast_dds")
    string(MAKE_C_IDENTIFIER "${_astra_fd_package_dir}" _astra_fd_package_slug)
    set(_astra_fd_package_out "${CMAKE_CURRENT_BINARY_DIR}/package/${_astra_fd_package_slug}")
    configure_package_config_file(
        "${_astra_fd_root}/cmake/fast_dds-config.cmake.in"
        "${_astra_fd_package_out}/fast_dds-config.cmake"
        INSTALL_DESTINATION "${_astra_fd_package_dir}")
    write_basic_package_version_file(
        "${_astra_fd_package_out}/fast_dds-config-version.cmake"
        VERSION ${_astra_fd_version}
        COMPATIBILITY SameMajorVersion)
    install(FILES
        "${_astra_fd_package_out}/fast_dds-config.cmake"
        "${_astra_fd_package_out}/fast_dds-config-version.cmake"
        DESTINATION "${_astra_fd_package_dir}"
        COMPONENT astra_fastdds)
endforeach ()

message(STATUS
    "astra_fastdds: vendored Fast DDS ${_astra_fd_version} -> ${_astra_fd_stage} (target fast_dds::fast_dds)")
