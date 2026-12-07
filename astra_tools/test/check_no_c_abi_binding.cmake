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
# The static half of the layering (docs/design/astra_tools.md section 4.4): the tools
# bind no shared library of their own -- every reference to the C ABI lives in
# astra_rclpy -- so a file of this module that grows one back fails here instead of in a
# review. The check is the CTest astra_tools.static_no_c_abi_binding.
#
# Usage: cmake -DASTRA_TOOLS_SOURCE_DIR=<module directory> -P check_no_c_abi_binding.cmake

if (NOT ASTRA_TOOLS_SOURCE_DIR)
    message(FATAL_ERROR "${CMAKE_CURRENT_LIST_FILE}: ASTRA_TOOLS_SOURCE_DIR is not set")
endif ()

# The two tokens are assembled instead of written out, so that this file -- which the
# check below reads like any other -- does not match the pattern it looks for.
string(CONCAT _astra_tools_binding_pattern "ct" "ypes" "|CD" "LL")

file(GLOB_RECURSE _astra_tools_files
    "${ASTRA_TOOLS_SOURCE_DIR}/CMakeLists.txt"
    "${ASTRA_TOOLS_SOURCE_DIR}/README.md"
    "${ASTRA_TOOLS_SOURCE_DIR}/include/*"
    "${ASTRA_TOOLS_SOURCE_DIR}/src/*"
    "${ASTRA_TOOLS_SOURCE_DIR}/shim/*"
    "${ASTRA_TOOLS_SOURCE_DIR}/python/*.py"
    "${ASTRA_TOOLS_SOURCE_DIR}/test/*")
list(SORT _astra_tools_files)

set(_astra_tools_offenders "")
foreach (_astra_tools_file IN LISTS _astra_tools_files)
    if (IS_DIRECTORY "${_astra_tools_file}" OR _astra_tools_file STREQUAL CMAKE_CURRENT_LIST_FILE)
        continue ()
    endif ()
    file(READ "${_astra_tools_file}" _astra_tools_content)
    if (_astra_tools_content MATCHES "${_astra_tools_binding_pattern}")
        list(APPEND _astra_tools_offenders "${_astra_tools_file}")
    endif ()
endforeach ()

if (_astra_tools_offenders)
    string(REPLACE ";" "\n  " _astra_tools_offenders_text "${_astra_tools_offenders}")
    message(FATAL_ERROR
        "the tools bind no C ABI of their own (astra_rclpy owns that layer), and these "
        "files reach for it directly:\n  ${_astra_tools_offenders_text}")
endif ()
message(STATUS "astra_tools: no direct C ABI binding in ${ASTRA_TOOLS_SOURCE_DIR}")
