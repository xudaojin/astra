# The Astra examples.
#
# One style only: nodes derive from astra::Node and use the astra:: facade through
# the umbrella header. Nothing here includes an internal header of astra_rclcpp.

if (NOT ASTRA_BUILD_EXAMPLES)
    return()
endif ()
if (NOT COMMAND astra_generate_messages OR NOT TARGET astra_idl)
    message(STATUS "examples: astra_idl is not in this build, skipping the examples")
    return()
endif ()
if (NOT TARGET astra_rclcpp)
    message(STATUS "examples: astra_rclcpp is not in this build, skipping the examples")
    return()
endif ()

if (NOT COMMAND astra_find_protobuf)
    include(astra_protobuf)
endif ()
astra_find_protobuf()

find_package(Threads REQUIRED)

# --- message packages -------------------------------------------------------
# SHARED, because the generated .astra.cc registers the TypeSupport in the
# process-wide TypeRegistry from a static initializer (docs/03 D12).

# std_msgs/msg/String counterpart: keeps the familiar message.set_data(...) /
# message->data() shape in the publisher/subscriber examples.
add_library(astra_example_string SHARED)
astra_target_defaults(astra_example_string)
target_link_libraries(astra_example_string PUBLIC astra::typesupport)
astra_generate_messages(TARGET astra_example_string PROTOS proto/std_string.proto)

# The message used by the README snippet.
add_library(astra_example_vehicle_state SHARED)
astra_target_defaults(astra_example_vehicle_state)
target_link_libraries(astra_example_vehicle_state PUBLIC astra::typesupport)
astra_generate_messages(TARGET astra_example_vehicle_state PROTOS proto/vehicle_state.proto)

# --- the two-process pair ---------------------------------------------------
foreach (_astra_example publisher subscriber)
    add_executable(astra_example_${_astra_example} src/${_astra_example}.cc)
    astra_target_defaults(astra_example_${_astra_example})
    target_link_libraries(astra_example_${_astra_example} PRIVATE
        astra::rclcpp astra_example_string astra::protobuf astra::logging)
endforeach ()

# --- the README snippet, byte for byte --------------------------------------
add_executable(astra_example_readme readme_example.cc)
astra_target_defaults(astra_example_readme)
target_link_libraries(astra_example_readme PRIVATE astra::rclcpp astra_example_vehicle_state)

# --- tests ------------------------------------------------------------------
if (ASTRA_BUILD_TESTS AND TARGET astra_rmw_cyclonedds_cpp)
    add_test(NAME examples.readme_snippet COMMAND $<TARGET_FILE:astra_example_readme> --domain-id 8)
    set_tests_properties(examples.readme_snippet PROPERTIES
        TIMEOUT 60)

    # Subscriber becomes ready, publisher sends three samples at 2 Hz,
    # subscriber must receive all three.
    add_test(NAME examples.two_process
        COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/test/two_process.sh"
        $<TARGET_FILE:astra_example_subscriber> $<TARGET_FILE:astra_example_publisher> 11 3)
    set_tests_properties(examples.two_process PROPERTIES
        TIMEOUT 180)
endif ()
