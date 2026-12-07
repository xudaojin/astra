# IDL-first S0 spike (D18). Deliberately standalone: it does not include any
# Astra module and is not part of the top-level build. Point
# ASTRA_CYCLONEDDS_STAGE at a Cyclone install/stage (run.sh defaults to the
# in-tree one under <repo>/build/third_party/cyclone) or let find_package find
# a system CycloneDDS.
cmake_minimum_required(VERSION 3.16)
project(idl_first_spike LANGUAGES C CXX)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ASTRA_CYCLONEDDS_STAGE is this spike's own knob (the tree exports no such
# variable): a -D wins, the environment variable is the fallback.
if(NOT ASTRA_CYCLONEDDS_STAGE AND DEFINED ENV{ASTRA_CYCLONEDDS_STAGE})
  set(ASTRA_CYCLONEDDS_STAGE "$ENV{ASTRA_CYCLONEDDS_STAGE}")
endif()
if(ASTRA_CYCLONEDDS_STAGE)
  list(PREPEND CMAKE_PREFIX_PATH "${ASTRA_CYCLONEDDS_STAGE}")
  message(STATUS "idl_first: Cyclone stage ${ASTRA_CYCLONEDDS_STAGE}")
endif()

find_package(CycloneDDS REQUIRED)

# --- generated C types + topic descriptor (question 2) ----------------------
set(SPIKE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
set(GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(GEN_SRC "${GEN_DIR}/status.c")
set(GEN_HDR "${GEN_DIR}/status.h")

add_custom_command(
  OUTPUT "${GEN_SRC}" "${GEN_HDR}"
  COMMAND "${CMAKE_COMMAND}" -E make_directory "${GEN_DIR}"
  COMMAND "$<TARGET_FILE:CycloneDDS::idlc>" -l c -o "${GEN_DIR}"
          "${SPIKE_DIR}/status.idl"
  DEPENDS "${SPIKE_DIR}/status.idl"
  COMMENT "idlc -l c status.idl"
  VERBATIM)

add_library(spike_status_types STATIC "${GEN_SRC}")
target_include_directories(spike_status_types PUBLIC "${GEN_DIR}")
target_link_libraries(spike_status_types PUBLIC CycloneDDS::ddsc)

set(SPIKE_PROGRAMS idl_status_loopback idl_status_pub idl_status_sub)
foreach(program IN LISTS SPIKE_PROGRAMS)
  add_executable(${program} "${program}.c" spike_util.c status_sample.c)
  target_link_libraries(${program} PRIVATE spike_status_types)
  target_link_libraries(${program} PRIVATE CycloneDDS::ddsc)
endforeach()

# --- AST spike (question 1) -------------------------------------------------
if(TARGET CycloneDDS::idl)
  add_executable(ast_dump ast_dump.cc)
  target_link_libraries(ast_dump PRIVATE CycloneDDS::idl)
  message(STATUS "idl_first: AST spike enabled (CycloneDDS::idl is available)")
else()
  message(WARNING
    "idl_first: CycloneDDS::idl is not exported by this Cyclone install, "
    "question 1 cannot be exercised against it")
endif()

enable_testing()
if(TARGET ast_dump)
  add_test(NAME spike.ast_dump
           COMMAND ast_dump "${SPIKE_DIR}/status.idl")
endif()
add_test(NAME spike.loopback COMMAND idl_status_loopback)
