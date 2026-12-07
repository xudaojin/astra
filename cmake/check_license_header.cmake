# License-header guard, run as a CTest:
#   cmake -DASTRA_SOURCE_DIR=<repo> -P cmake/check_license_header.cmake
#
# Every C/C++ source file must start with the Waytous Apache-2.0 header. Generated
# artefacts (astra_idl/test/golden) are exempt: they are byte-compared against the
# generator output, so a header there would have to be emitted by the generator.
#
# Shell scripts, .proto and .cmake files are deliberately out of scope: the header
# block is C syntax and would be a syntax error in those languages.

if(NOT ASTRA_SOURCE_DIR)
    message(FATAL_ERROR "check_license_header: ASTRA_SOURCE_DIR is not set")
endif()

set(_astra_offenders "")

file(GLOB _astra_roots "${ASTRA_SOURCE_DIR}/astra_*" "${ASTRA_SOURCE_DIR}/examples")
foreach(_astra_root IN LISTS _astra_roots)
    if(NOT IS_DIRECTORY "${_astra_root}")
        continue()
    endif()
    file(GLOB_RECURSE _astra_sources "${_astra_root}/*.cc" "${_astra_root}/*.hpp" "${_astra_root}/*.c")
    foreach(_astra_source IN LISTS _astra_sources)
        # Vendored third-party sources keep their upstream licence headers.
        if(_astra_source MATCHES "/astra_idl/test/golden/" OR _astra_source MATCHES "/third_party/")
            continue()
        endif()
        file(READ "${_astra_source}" _astra_head LIMIT 400)
        if(NOT _astra_head MATCHES "The Waytous Authors")
            list(APPEND _astra_offenders "${_astra_source}")
        endif()
    endforeach()
endforeach()

if(_astra_offenders)
    list(LENGTH _astra_offenders _astra_count)
    string(REPLACE ";" "\n  " _astra_pretty "${_astra_offenders}")
    message(FATAL_ERROR
        "${_astra_count} source file(s) are missing the Waytous license header:\n  ${_astra_pretty}")
endif()

message(STATUS "check_license_header: every C/C++ source carries the license header")
