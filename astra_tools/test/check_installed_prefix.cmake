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
# The installed prefix is the product (docs/design/astra_tools.md section 2), so this
# script installs the build tree into a directory of its own and then uses the installed
# bin/astra the way a user does: PATH, PYTHONPATH and LD_LIBRARY_PATH point at that
# prefix and nothing else does. It is the CTest astra_tools.installed_prefix.
#
# Three things the build tree cannot show are pinned here: cmake --install runs to
# completion, the bindir carries the one entry point (and none of the per-group
# binaries it replaced), and an installed tool finds its package, its libraries and its
# backend outside the build tree -- an empty domain answers exit code 0.
#
# Usage:
#   cmake -DASTRA_TOOLS_BUILD_DIR=<build> -DASTRA_TOOLS_INSTALL_DIR=<dir> \
#         -DASTRA_TOOLS_PYTHON=<python3> -DASTRA_TOOLS_BINDIR=bin \
#         -DASTRA_TOOLS_LIBDIR=lib -DASTRA_TOOLS_DATADIR=share \
#         -P check_installed_prefix.cmake

if (NOT ASTRA_TOOLS_BUILD_DIR OR NOT ASTRA_TOOLS_INSTALL_DIR OR NOT ASTRA_TOOLS_PYTHON)
    message(FATAL_ERROR "${CMAKE_CURRENT_LIST_FILE}: BUILD_DIR, INSTALL_DIR and PYTHON are required")
endif ()
if (NOT ASTRA_TOOLS_BINDIR)
    set(ASTRA_TOOLS_BINDIR "bin")
endif ()
if (NOT ASTRA_TOOLS_LIBDIR)
    set(ASTRA_TOOLS_LIBDIR "lib")
endif ()
if (NOT ASTRA_TOOLS_DATADIR)
    set(ASTRA_TOOLS_DATADIR "share")
endif ()

# --- the install -------------------------------------------------------------

file(REMOVE_RECURSE "${ASTRA_TOOLS_INSTALL_DIR}")
execute_process(
    COMMAND ${CMAKE_COMMAND} --install "${ASTRA_TOOLS_BUILD_DIR}"
            --prefix "${ASTRA_TOOLS_INSTALL_DIR}"
    RESULT_VARIABLE _astra_tools_result
    OUTPUT_VARIABLE _astra_tools_output
    ERROR_VARIABLE _astra_tools_error)
if (NOT _astra_tools_result EQUAL 0)
    message(FATAL_ERROR "cmake --install failed (${_astra_tools_result}):\n"
        "${_astra_tools_output}\n${_astra_tools_error}")
endif ()

# --- the entry point of the prefix -------------------------------------------

set(_astra_tools_astra "${ASTRA_TOOLS_INSTALL_DIR}/${ASTRA_TOOLS_BINDIR}/astra")
if (NOT EXISTS "${_astra_tools_astra}")
    message(FATAL_ERROR "the installed prefix carries no ${ASTRA_TOOLS_BINDIR}/astra")
endif ()
foreach (_astra_tools_removed astra-topic astra-node)
    if (EXISTS "${ASTRA_TOOLS_INSTALL_DIR}/${ASTRA_TOOLS_BINDIR}/${_astra_tools_removed}")
        message(FATAL_ERROR "the installed prefix still carries ${_astra_tools_removed}; ${ASTRA_TOOLS_BINDIR}/astra is the one entry point")
    endif ()
endforeach ()

# --- the completion the prefix carries ---------------------------------------
#
# The script is what setup.bash sources (docs/06-install-layout.md section 5), so an
# install without it is a prefix whose tab completion silently never works: the two
# halves are checked together, the file and the line that reads it.
set(_astra_tools_completion
    "${ASTRA_TOOLS_INSTALL_DIR}/${ASTRA_TOOLS_DATADIR}/astra/completion/astra.bash")
if (NOT EXISTS "${_astra_tools_completion}")
    message(FATAL_ERROR "the installed prefix carries no ${ASTRA_TOOLS_DATADIR}/astra/completion/astra.bash")
endif ()
file(READ "${_astra_tools_completion}" _astra_tools_completion_text)
if (NOT _astra_tools_completion_text MATCHES "_astra_completion")
    message(FATAL_ERROR "${_astra_tools_completion} defines no completion function")
endif ()
file(READ "${ASTRA_TOOLS_INSTALL_DIR}/setup.bash" _astra_tools_setup_bash)
if (NOT _astra_tools_setup_bash MATCHES "completion/astra.bash")
    message(FATAL_ERROR "the installed setup.bash does not source the completion script")
endif ()

# --- the environment of a prefix, and nothing else ----------------------------

# The three variables a user sets; the shim finds the package through them, the
# loader finds the libraries through them, and the backend plugin is looked up from
# the rcl library, i.e. inside the same prefix.
get_filename_component(_astra_tools_python_dir "${ASTRA_TOOLS_PYTHON}" DIRECTORY)
set(_astra_tools_python_root "${ASTRA_TOOLS_INSTALL_DIR}/${ASTRA_TOOLS_DATADIR}/astra/python")
set(_astra_tools_environment
    "PATH=${_astra_tools_python_dir}:/usr/local/bin:/usr/bin:/bin"
    "PYTHONPATH=${_astra_tools_python_root}"
    "LD_LIBRARY_PATH=${ASTRA_TOOLS_INSTALL_DIR}/${ASTRA_TOOLS_LIBDIR}"
    # A private runtime dir: `topic list` auto-starts a graph daemon, and without this
    # the test reuses the daemon of the real user session and leaves it running.
    "XDG_RUNTIME_DIR=${ASTRA_TOOLS_INSTALL_DIR}/daemon-runtime")
if (NOT EXISTS "${_astra_tools_python_root}/astra_tools/astra_cli.py")
    message(FATAL_ERROR "the installed prefix carries no package at ${_astra_tools_python_root}/astra_tools")
endif ()

execute_process(
    COMMAND ${CMAKE_COMMAND} -E env ${_astra_tools_environment} "${_astra_tools_astra}" topic list
    RESULT_VARIABLE _astra_tools_result
    OUTPUT_VARIABLE _astra_tools_output
    ERROR_VARIABLE _astra_tools_error
    TIMEOUT 300)
if (NOT _astra_tools_result EQUAL 0)
    message(FATAL_ERROR "the installed `astra topic list` exited with ${_astra_tools_result}:\n${_astra_tools_output}\n${_astra_tools_error}")
endif ()
if (NOT _astra_tools_output MATCHES "TOPIC")
    message(FATAL_ERROR "the installed `astra topic list` printed no table: \n${_astra_tools_output}")
endif ()

execute_process(
    COMMAND ${CMAKE_COMMAND} -E env ${_astra_tools_environment} "${_astra_tools_astra}" --help
    RESULT_VARIABLE _astra_tools_result
    OUTPUT_VARIABLE _astra_tools_output
    ERROR_VARIABLE _astra_tools_error
    TIMEOUT 300)
if (NOT _astra_tools_result EQUAL 0)
    message(FATAL_ERROR "the installed `astra --help` exited with ${_astra_tools_result}:\n${_astra_tools_output}\n${_astra_tools_error}")
endif ()
if (NOT _astra_tools_output MATCHES "planned")
    message(FATAL_ERROR "the installed `astra --help` does not list the planned groups: \n${_astra_tools_output}")
endif ()

# Stop the daemon the commands above auto-started, so a test run leaves no process behind.
execute_process(
    COMMAND ${CMAKE_COMMAND} -E env ${_astra_tools_environment} "${_astra_tools_astra}" daemon stop
    RESULT_VARIABLE _astra_tools_daemon_result
    OUTPUT_VARIABLE _astra_tools_daemon_output
    ERROR_VARIABLE _astra_tools_daemon_error
    TIMEOUT 60)
if (NOT _astra_tools_daemon_result EQUAL 0)
    message(FATAL_ERROR "the installed `astra daemon stop` exited with ${_astra_tools_daemon_result}: ${_astra_tools_daemon_output} ${_astra_tools_daemon_error}")
endif ()

message(STATUS "astra_tools: ${ASTRA_TOOLS_INSTALL_DIR} installs and runs bin/astra")
