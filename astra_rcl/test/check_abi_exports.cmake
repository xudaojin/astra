# Verify that the dynamic symbol table of libastra_rcl.so is exactly the C ABI:
# every defined dynamic symbol must start with astra_rcl_.
#
# Run with: cmake -DLIBRARY=<path to libastra_rcl.so> -P check_abi_exports.cmake

if (NOT DEFINED LIBRARY)
    message(FATAL_ERROR "check_abi_exports: pass -DLIBRARY=<path to the shared library>")
endif ()

find_program(ASTRA_NM_EXECUTABLE nm)
if (NOT ASTRA_NM_EXECUTABLE)
    message(FATAL_ERROR "check_abi_exports: nm was not found")
endif ()

execute_process(
    COMMAND ${ASTRA_NM_EXECUTABLE} -D --defined-only ${LIBRARY}
    OUTPUT_VARIABLE symbols
    RESULT_VARIABLE result)
if (NOT result EQUAL 0)
    message(FATAL_ERROR "check_abi_exports: nm failed on ${LIBRARY}")
endif ()

string(REGEX MATCHALL "[^\n]+" lines "${symbols}")
set(unexpected "")
set(count 0)
foreach (line IN LISTS lines)
    string(REGEX REPLACE "^.*[ \t]" "" symbol "${line}")
    if (symbol MATCHES "^astra_rcl_")
        math(EXPR count "${count} + 1")
    else ()
        list(APPEND unexpected "${line}")
    endif ()
endforeach ()

if (unexpected)
    string(REPLACE ";" "\n  " pretty "${unexpected}")
    message(FATAL_ERROR "check_abi_exports: symbols outside the astra_rcl_ C ABI:\n  ${pretty}")
endif ()
if (count LESS 40)
    message(FATAL_ERROR "check_abi_exports: only ${count} astra_rcl_ symbols were exported")
endif ()

message(STATUS "check_abi_exports: ${count} astra_rcl_ symbols, no leakage")
