# A consumer project that uses ONLY the installed Astra package.
#
# This is intentionally a separate CMake project (the superbuild never adds it):
# it proves the delivered package is usable by someone who has no access to the
# Astra sources. Build it against an install prefix, e.g.
#   cmake -S examples/external_consumer -B /tmp/consumer \
#         -DCMAKE_PREFIX_PATH=<astra install prefix>
cmake_minimum_required(VERSION 3.16)
project(astra_external_consumer CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(astra REQUIRED)

add_executable(talker src/talker.cc)
astra_generate_messages(TARGET talker PROTOS proto/sensor.proto)
target_link_libraries(talker PRIVATE astra::rclcpp)

add_executable(listener src/listener.cc)
astra_generate_messages(TARGET listener PROTOS proto/sensor.proto)
target_link_libraries(listener PRIVATE astra::rclcpp)
