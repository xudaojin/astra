# A consumer project that uses ONLY the installed Astra package.
#
# This is intentionally a separate CMake project (the superbuild never adds it):
# it proves the delivered package is usable by someone who has no access to the
# Astra sources.
#
# The message types are IDL (docs/07-idl-first-roadmap.md): astra_generate_idl_types()
# runs the *installed* bin/astra_idl_gen and bin/idlc, so the consumer needs no source
# tree of ours -- only the prefix. TYPE_SUPPORT_BRIDGE is what gives the generated types
# a TypeSupportPtr, i.e. what makes them publishable.
#
#   cmake -S examples/external_consumer -B /tmp/consumer \
#         -DCMAKE_PREFIX_PATH=<astra install prefix>
cmake_minimum_required(VERSION 3.16)
# C as well as C++: the IDL path compiles the dds_topic_descriptor_t that idlc -l c
# emits into <target> together with the C++ structs.
project(astra_external_consumer C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(astra REQUIRED)

# astra_generate_idl_types() comes from the installed astraConfig.cmake (docs/05-packaging.md
# section 5), so a consumer needs no include of its own -- this file is the proof.

# astra_generate_idl_types() attaches the generated sources to an existing target,
# so it is called after add_executable(). Each target generates its own copy: the
# generation directory is per target.
add_executable(talker src/talker.cc)
astra_generate_idl_types(TARGET talker IDLS idl/sensor.idl TYPE_SUPPORT_BRIDGE)
target_link_libraries(talker PRIVATE astra::rclcpp)

add_executable(listener src/listener.cc)
astra_generate_idl_types(TARGET listener IDLS idl/sensor.idl TYPE_SUPPORT_BRIDGE)
target_link_libraries(listener PRIVATE astra::rclcpp)
