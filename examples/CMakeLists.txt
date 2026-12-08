# The Astra examples.
#
# One style only: nodes derive from astra::Node and use the astra:: facade through
# the umbrella header. Nothing here includes an internal header of astra_rclcpp.
#
# The message types are IDL (D18): one astra_generate_idl_types() call produces the
# per type headers the sources include, the schema tables and the type registry of
# docs/09-type-registry.md. This directory has exactly one schema language and one
# generation call; examples/proto was deleted by S5 (docs/07-idl-first-roadmap.md).

if (NOT ASTRA_BUILD_EXAMPLES)
    return()
endif ()
if (NOT COMMAND astra_generate_idl_types OR NOT TARGET astra_idl)
    message(STATUS "examples: astra_idl is not in this build, skipping the examples")
    return()
endif ()
if (NOT TARGET astra_rclcpp)
    message(STATUS "examples: astra_rclcpp is not in this build, skipping the examples")
    return()
endif ()

find_package(Threads REQUIRED)

# --- message package --------------------------------------------------------
# SHARED, because the generated translation units carry the process-wide pieces of a
# type (schema tables, XCDR1 codec bridge, DDS descriptor), and a second statically
# linked copy would register a different TypeSupportHandle than the one the examples publish
# with.
#
# TYPE_SUPPORT_BRIDGE adds <stem>_type_support.cc, the only translation unit that may
# instantiate the codec; without it type_support_of<T>() has no TypeSupportPtr and the
# examples cannot publish (docs/design/astra_typesupport.md section 9.10).
#
# INSTALL_REGISTRY: the examples are the real "message package" of this tree, so its
# types are what <prefix>/share/astra/types/astra_examples/index.json describes; test
# fixtures deliberately install nothing (docs/09-type-registry.md section 2).
#
# idl/std_string.idl declares StringData, not String: "String" collides with the IDL
# keyword "string" (docs/07-idl-first-roadmap.md section 4.1).
add_library(astra_example_idl_msgs SHARED)
astra_target_defaults(astra_example_idl_msgs)
target_link_libraries(astra_example_idl_msgs PUBLIC astra::idl)

# The generated headers of these types are installed (INSTALL_HEADERS below, into
# astra-idl.deb next to their registry), so the library that carries their schema
# tables and DDS descriptors has to be installed too: a header a consumer can include
# but cannot link against is a trap, not a feature.
install(TARGETS astra_example_idl_msgs
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT astra_idl
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT astra_idl)
astra_generate_idl_types(TARGET astra_example_idl_msgs
    IDLS idl/std_string.idl idl/vehicle_state.idl idl/status.idl
    PACKAGE astra_examples
    INSTALL_REGISTRY
    # The generated headers land at the paths of their type names, i.e.
    # <prefix>/include/astra/demo/strings/string.hpp, astra/msg/vehicle_state.hpp and
    # aos/status/msg/*.hpp. One entry per namespace directory of the three .idl files
    # (docs/08-type-model.md §3.2); the examples are not a package of their own, so they
    # ship in astra-idl.deb like the registry above.
    INSTALL_HEADERS astra/demo/strings astra/msg aos/status/msg
    TYPE_SUPPORT_BRIDGE)

# --- the two-process pairs --------------------------------------------------
#   publisher/subscriber                  astra.demo.strings.StringData on "chatter"
#   status_publisher/status_subscriber    aos.status.msg.StatusSnapshot on /aos/status
#
# One extra round of the same recipe: the string demo publishes at 10 Hz, the status
# demo publishes a whole status frame at 1 Hz.
foreach (_astra_example publisher subscriber status_publisher status_subscriber)
    add_executable(astra_example_${_astra_example} src/${_astra_example}.cc)
    astra_target_defaults(astra_example_${_astra_example})
    target_link_libraries(astra_example_${_astra_example} PRIVATE
        astra::rclcpp astra_example_idl_msgs astra::logging)
endforeach ()

# --- the README snippet, byte for byte --------------------------------------
# astra_rclcpp/README.md section 4 carries the same program: change one, change the
# other (CTest: examples.readme_snippet).
#   imu_pub_node/imu_sub_node            sensor_msgs::msg::Imu on "imu/data_raw"
#
# The IMU pair is the cross-package example: sensor_msgs::msg::Imu nests
# std_msgs::msg::Header (builtin_interfaces::msg::Time) and geometry_msgs members, so
# it links the three message packages instead of generating its own types.
foreach (_astra_imu_example imu_pub_node imu_sub_node)
    string(REPLACE "_node" "" _astra_imu_name "${_astra_imu_example}")
    add_executable("astra_example_${_astra_imu_name}" "src/${_astra_imu_example}.cc")
    astra_target_defaults("astra_example_${_astra_imu_name}")
    target_link_libraries("astra_example_${_astra_imu_name}" PRIVATE
        astra::rclcpp astra::sensor_msgs astra::std_msgs astra::geometry_msgs
        astra::builtin_interfaces)
endforeach ()

add_executable(astra_example_readme readme_example.cc)
astra_target_defaults(astra_example_readme)
target_link_libraries(astra_example_readme PRIVATE astra::rclcpp astra_example_idl_msgs)

# --- tests ------------------------------------------------------------------
if (ASTRA_BUILD_TESTS AND TARGET astra_rmw_cyclonedds_cpp)
    add_test(NAME examples.readme_snippet COMMAND $<TARGET_FILE:astra_example_readme> --domain-id 8)
    set_tests_properties(examples.readme_snippet PROPERTIES
        TIMEOUT 60)

    # Subscriber becomes ready, publisher sends three samples at 10 Hz,
    # subscriber must receive all three.
    add_test(NAME examples.two_process
        COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/test/two_process.sh"
        $<TARGET_FILE:astra_example_subscriber> $<TARGET_FILE:astra_example_publisher> 11 3)
    set_tests_properties(examples.two_process PROPERTIES
        TIMEOUT 180)

    # One frame carries all six status groups, so every one of them must cross the
    # process boundary, not merely the first.
    add_test(NAME examples.status_two_process
        COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/test/status_two_process.sh"
        $<TARGET_FILE:astra_example_status_subscriber> $<TARGET_FILE:astra_example_status_publisher> 12 2)
    set_tests_properties(examples.status_two_process PROPERTIES
        TIMEOUT 180)

    # The IMU pair is the cross-package end-to-end test: header (std_msgs +
    # builtin_interfaces) and the geometry_msgs members must all survive the trip.
    if (TARGET astra::sensor_msgs)
        add_test(NAME examples.imu_two_process
            COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/test/imu_two_process.sh"
            $<TARGET_FILE:astra_example_imu_sub> $<TARGET_FILE:astra_example_imu_pub> 13 3)
        set_tests_properties(examples.imu_two_process PROPERTIES
            TIMEOUT 180)
    endif ()
endif ()
