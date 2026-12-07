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
# @date    2026-12-07
# ==============================================================================
#
# The installed setup scripts are the product (docs/06-install-layout.md section 5), so
# this check installs the tree into a prefix of its own and then uses it the way a user
# does: no PATH, no PYTHONPATH, no LD_LIBRARY_PATH and no CMAKE_PREFIX_PATH of the build
# tree are visible to the shell that sources them. It is the CTest astra.installed_setup;
# check_installed_setup.sh is the shell half and holds the expectations.
#
# The scripts name the CMAKE_INSTALL_PREFIX of the build that generated them, and a build
# configured for /opt/astra cannot write there without root. So the check configures a
# second tree under the build directory whose prefix is the one this test owns -- nothing
# is ever built in it, it exists to generate the three scripts for that prefix -- and
# installs the astra component from there. The artefacts the scripts point at come from
# the build under test, installed with --prefix into the same directory; that install
# comes first, because it would otherwise overwrite the scripts with ones that name the
# prefix of the build under test instead of the prefix of this check.
#
# Usage:
#   cmake -DASTRA_SETUP_SOURCE_DIR=<repo> -DASTRA_SETUP_BUILD_DIR=<build>
#         -DASTRA_SETUP_TEST_ROOT=<dir> [-DASTRA_SETUP_GENERATOR=<generator>]
#         [-DASTRA_SETUP_BUILD_TYPE=<type>] -P check_installed_setup.cmake

if (NOT ASTRA_SETUP_SOURCE_DIR OR NOT ASTRA_SETUP_BUILD_DIR OR NOT ASTRA_SETUP_TEST_ROOT)
    message(FATAL_ERROR "${CMAKE_CURRENT_LIST_FILE}: ASTRA_SETUP_SOURCE_DIR, ASTRA_SETUP_BUILD_DIR and ASTRA_SETUP_TEST_ROOT are required")
endif ()

find_program(ASTRA_SETUP_BASH bash)
if (NOT ASTRA_SETUP_BASH)
    message(FATAL_ERROR "astra.installed_setup: bash is required to source the installed scripts")
endif ()

set(_astra_setup_prefix "${ASTRA_SETUP_TEST_ROOT}/prefix")
set(_astra_setup_tree "${ASTRA_SETUP_TEST_ROOT}/configure")
set(_astra_setup_work "${ASTRA_SETUP_TEST_ROOT}/work")

file(REMOVE_RECURSE "${ASTRA_SETUP_TEST_ROOT}")
file(MAKE_DIRECTORY "${_astra_setup_work}")

# --- a tree that names this prefix, without building anything -----------------
set(_astra_setup_configure
    "${CMAKE_COMMAND}" -S "${ASTRA_SETUP_SOURCE_DIR}" -B "${_astra_setup_tree}"
    "-DCMAKE_INSTALL_PREFIX=${_astra_setup_prefix}"
    -DASTRA_BUILD_TESTS=OFF
    -DASTRA_BUILD_EXAMPLES=OFF)
if (ASTRA_SETUP_GENERATOR)
    list(APPEND _astra_setup_configure -G "${ASTRA_SETUP_GENERATOR}")
endif ()
if (ASTRA_SETUP_BUILD_TYPE)
    list(APPEND _astra_setup_configure "-DCMAKE_BUILD_TYPE=${ASTRA_SETUP_BUILD_TYPE}")
endif ()
execute_process(COMMAND ${_astra_setup_configure}
    RESULT_VARIABLE _astra_setup_status
    OUTPUT_VARIABLE _astra_setup_output
    ERROR_VARIABLE _astra_setup_error)
if (NOT _astra_setup_status EQUAL 0)
    message(FATAL_ERROR "configuring the test prefix failed (${_astra_setup_status}):\n"
        "${_astra_setup_output}\n${_astra_setup_error}")
endif ()

# --- the prefix an install leaves behind --------------------------------------
execute_process(COMMAND "${CMAKE_COMMAND}" --install "${ASTRA_SETUP_BUILD_DIR}"
        --prefix "${_astra_setup_prefix}"
    RESULT_VARIABLE _astra_setup_status
    OUTPUT_VARIABLE _astra_setup_output
    ERROR_VARIABLE _astra_setup_error)
if (NOT _astra_setup_status EQUAL 0)
    message(FATAL_ERROR "cmake --install --prefix ${_astra_setup_prefix} failed (${_astra_setup_status}):\n"
        "${_astra_setup_output}\n${_astra_setup_error}")
endif ()

execute_process(COMMAND "${CMAKE_COMMAND}" --install "${_astra_setup_tree}" --component astra
    RESULT_VARIABLE _astra_setup_status
    OUTPUT_VARIABLE _astra_setup_output
    ERROR_VARIABLE _astra_setup_error)
if (NOT _astra_setup_status EQUAL 0)
    message(FATAL_ERROR "cmake --install --component astra failed (${_astra_setup_status}):\n"
        "${_astra_setup_output}\n${_astra_setup_error}")
endif ()

# --- the behaviour of the installed scripts -----------------------------------
get_filename_component(_astra_setup_harness "${CMAKE_CURRENT_LIST_FILE}" DIRECTORY)
set(_astra_setup_harness "${_astra_setup_harness}/check_installed_setup.sh")
if (NOT EXISTS "${_astra_setup_harness}")
    message(FATAL_ERROR "${_astra_setup_harness} is missing")
endif ()

execute_process(COMMAND "${ASTRA_SETUP_BASH}" "${_astra_setup_harness}"
        "${_astra_setup_prefix}" "${_astra_setup_work}"
    RESULT_VARIABLE _astra_setup_status
    OUTPUT_VARIABLE _astra_setup_output
    ERROR_VARIABLE _astra_setup_error)
if (NOT _astra_setup_status EQUAL 0)
    message(FATAL_ERROR "the installed setup scripts do not behave (${_astra_setup_status}):\n"
        "${_astra_setup_output}\n${_astra_setup_error}")
endif ()

# One line per case the scripts promise, so a green test says what it covered.
string(STRIP "${_astra_setup_output}" _astra_setup_output)
message(STATUS "${_astra_setup_output}")
message(STATUS "astra.installed_setup: ${_astra_setup_prefix} installs and sources")
