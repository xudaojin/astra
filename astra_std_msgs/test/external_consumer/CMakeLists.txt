# A consumer of the *installed* astra_std_msgs package.
#
# This is intentionally a separate CMake project (the superbuild never adds it): it proves
# that a project which has no access to the Astra sources can use astra_std_msgs::msg::Header
# -- the header a consumer writes, the library it links, the DDS type it registers -- and
# can still generate a message of its own from an .idl in the same target.
#
#   cmake -S astra_std_msgs/test/external_consumer -B /tmp/consumer \\
#         -DCMAKE_PREFIX_PATH=<astra install prefix>
#   cmake --build /tmp/consumer && /tmp/consumer/consumer
#
# Nothing here reaches into the source tree: find_package(astra) brings the exported
# targets and astra_generate_idl_types() (docs/design/astra_std_msgs.md section 8).
cmake_minimum_required(VERSION 3.16)
# C as well as C++: the IDL path compiles the dds_topic_descriptor_t that idlc -l c emits
# into <target> together with the C++ structs.
project(astra_std_msgs_external_consumer C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(astra REQUIRED)

add_executable(consumer src/main.cc)
# The local .idl is the consumer's own message; astra_generate_idl_types() comes from the
# installed astraConfig.cmake, so a consumer needs no include of its own.
astra_generate_idl_types(TARGET consumer IDLS idl/customer.idl TYPE_SUPPORT_BRIDGE)
# astra::std_msgs is the package under test; astra::builtin_interfaces is what Header's
# stamp is, and astra::typesupport is the codec template a round trip instantiates.
target_link_libraries(consumer PRIVATE
    astra::std_msgs
    astra::builtin_interfaces
    astra::typesupport)
