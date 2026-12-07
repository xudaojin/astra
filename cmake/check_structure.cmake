# Layout guard, run as a CTest:
#   cmake -DASTRA_SOURCE_DIR=<repo> -P cmake/check_structure.cmake
#
# src/ must contain only translation units. Implementation-private headers belong
# under include/astra/<module>/detail/ (not installed); public headers under
# include/astra/<module>/ (installed). Two conventions coexisted once and cost a
# review round, so the rule is enforced mechanically instead of by convention.

if (NOT ASTRA_SOURCE_DIR)
    message(FATAL_ERROR "check_structure: ASTRA_SOURCE_DIR is not set")
endif ()

file(GLOB _astra_module_dirs "${ASTRA_SOURCE_DIR}/astra_*")
set(_astra_offenders "")
foreach (_astra_dir IN LISTS _astra_module_dirs)
    if (IS_DIRECTORY "${_astra_dir}/src")
        file(GLOB_RECURSE _astra_headers "${_astra_dir}/src/*.hpp" "${_astra_dir}/src/*.h")
        # Vendored third-party trees keep their upstream layout.
        list(FILTER _astra_headers EXCLUDE REGEX "/third_party/")
        list(APPEND _astra_offenders ${_astra_headers})
    endif ()
endforeach ()

if (_astra_offenders)
    string(REPLACE ";" "\n  " _astra_pretty "${_astra_offenders}")
    message(FATAL_ERROR
        "src/ must contain only .cc files. Move these headers to include/astra/<module>/detail/:\n  "
        "${_astra_pretty}")
endif ()

message(STATUS "check_structure: src/ contains no headers")
