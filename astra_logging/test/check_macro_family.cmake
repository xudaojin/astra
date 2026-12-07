# Macro-family guard, run as a CTest:
#   cmake -DASTRA_SOURCE_DIR=<repo> -P astra_logging/test/check_macro_family.cmake
#
# astra_logging exposes exactly six user-facing logging macros - ALOGT, ALOGD, ALOGI,
# ALOGW, ALOGE, ALOGF - one per Kind, all writing to the default logger. A second,
# named spelling used to exist next to them; deleting it is only half the job, because
# the same copy/paste habit would bring it back. The absence is therefore asserted
# mechanically here instead of being caught in review:
#   1. alog.hpp defines exactly those six ALOG* macros;
#   2. no source, header or design document in the tree spells the removed name again.
#
# .cmake is out of scope for the C/C++ licence-header guard, which is what makes this
# the one place the removed spelling may appear at all - as the thing being searched for.

if (NOT ASTRA_SOURCE_DIR)
    message(FATAL_ERROR "check_macro_family: ASTRA_SOURCE_DIR is not set")
endif ()

set(_astra_header "${ASTRA_SOURCE_DIR}/astra_logging/include/astra/logging/alog.hpp")
if (NOT EXISTS "${_astra_header}")
    message(FATAL_ERROR "check_macro_family: ${_astra_header} not found")
endif ()

# --- 1. exactly six user-facing macros, one per Kind ------------------------------
file(STRINGS "${_astra_header}" _astra_defines REGEX "^#define ALOG")
list(LENGTH _astra_defines _astra_count)
string(REPLACE ";" "\n  " _astra_pretty "${_astra_defines}")
if (NOT _astra_count EQUAL 6)
    message(FATAL_ERROR
        "alog.hpp must define exactly 6 user-facing logging macros, found ${_astra_count}:\n  ${_astra_pretty}")
endif ()

set(_astra_names "")
foreach (_astra_line IN LISTS _astra_defines)
    if (_astra_line MATCHES "^#define (ALOG[A-Za-z0-9_]+)")
        list(APPEND _astra_names "${CMAKE_MATCH_1}")
    endif ()
endforeach ()
list(SORT _astra_names)
string(REPLACE ";" " " _astra_found "${_astra_names}")
set(_astra_wanted "ALOGD ALOGE ALOGF ALOGI ALOGT ALOGW")
if (NOT _astra_found STREQUAL _astra_wanted)
    message(FATAL_ERROR "alog.hpp defines '${_astra_found}', expected '${_astra_wanted}'")
endif ()

# --- 2. the removed named macro is spelled nowhere ---------------------------------
# Same scope as the acceptance command: every .hpp/.cc/.cpp/.md in the tree, minus the
# vendored and generated trees (third_party, build*, install).
set(_astra_removed "ALOG_NAMED")
file(GLOB_RECURSE _astra_candidates
    "${ASTRA_SOURCE_DIR}/*.hpp" "${ASTRA_SOURCE_DIR}/*.cc"
    "${ASTRA_SOURCE_DIR}/*.cpp" "${ASTRA_SOURCE_DIR}/*.md")
set(_astra_offenders "")
foreach (_astra_file IN LISTS _astra_candidates)
    if (_astra_file MATCHES "/(third_party|build[^/]*|install)/")
        continue()
    endif ()
    file(READ "${_astra_file}" _astra_body)
    string(FIND "${_astra_body}" "${_astra_removed}" _astra_position)
    if (NOT _astra_position EQUAL -1)
        list(APPEND _astra_offenders "${_astra_file}")
    endif ()
endforeach ()

if (_astra_offenders)
    list(LENGTH _astra_offenders _astra_count)
    string(REPLACE ";" "\n  " _astra_pretty "${_astra_offenders}")
    message(FATAL_ERROR
        "${_astra_count} file(s) still spell the removed '${_astra_removed}' macro:\n  ${_astra_pretty}")
endif ()

message(STATUS "check_macro_family: six ALOG macros, and the removed named variant is gone")
