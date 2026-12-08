/******************************************************************************
 * Copyright 2026 The Waytous Authors. All Rights Reserved.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 *
 * @author  xudaojin
 * @email   xudaojin@waytous.com
 * @date    2026-11-05
 *****************************************************************************/
// The header path of a type (docs/08-type-model.md §3.2): the IDL name as a path, with the
// last segment in rosidl's snake_case spelling. The conversion is the one ROS 2 applies to
// the same type name, so the file a port includes keeps the same spelling; the cases below
// are the ones that break a naive "insert an underscore before every capital".

#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "astra/idl/detail/idl_codegen.hpp"

namespace
{

    std::string header_of(const std::string& full_name)
    {
        astra::idl::detail::TypeModel type;
        type.full_name = full_name;
        return astra::idl::detail::header_name_of(type);
    }

} // namespace

/// One row per conversion: the two names rosidl's two steps disagree with a naive
/// implementation on (UInt64MultiArray: the "U" and the "Int64" are two words; PointCloud2:
/// a trailing digit starts no word) plus the names that look like them.
TEST(IdlHeaderName, ConvertsATypeNameTheWayRosidlDoes)
{
    const std::vector<std::pair<std::string, std::string>> cases = {
        {"Imu", "imu"},
        {"Header", "header"},
        {"String", "string"},
        {"StatusSnapshot", "status_snapshot"},
        {"NavSatFix", "nav_sat_fix"},
        {"MultiArrayLayout", "multi_array_layout"},
        // Consecutive capitals: the second one opens a word, the first one closes "U".
        {"UInt64MultiArray", "u_int64_multi_array"},
        {"UInt8", "u_int8"},
        {"UInt64", "u_int64"},
        // A digit is not a word start, and it splits from a following capital.
        {"PointCloud2", "point_cloud2"},
        {"JoyFeedbackArray", "joy_feedback_array"},
        {"MultiDOFJointState", "multi_dof_joint_state"},
        {"Pose2D", "pose2_d"},
        {"Vector3Stamped", "vector3_stamped"},
        // The word eaten by the first step is not split twice.
        {"ABc", "a_bc"},
    };
    for (const auto& one : cases)
    {
        EXPECT_EQ(astra::idl::detail::snake_case_of(one.first), one.second) << one.first;
    }
}

/// The same conversion seen from the other end: the path a user writes after
/// #include, namespace directories first.
TEST(IdlHeaderName, BuildsThePathOutOfTheNamespaces)
{
    EXPECT_EQ(header_of("sensor_msgs::msg::Imu"), "sensor_msgs/msg/imu.hpp");
    EXPECT_EQ(header_of("std_msgs::msg::Header"), "std_msgs/msg/header.hpp");
    EXPECT_EQ(header_of("std_msgs::msg::UInt64MultiArray"), "std_msgs/msg/u_int64_multi_array.hpp");
    EXPECT_EQ(header_of("sensor_msgs::msg::PointCloud2"), "sensor_msgs/msg/point_cloud2.hpp");
    EXPECT_EQ(header_of("sensor_msgs::msg::NavSatFix"), "sensor_msgs/msg/nav_sat_fix.hpp");
    EXPECT_EQ(header_of("geometry_msgs::msg::MultiArrayLayout"),
              "geometry_msgs/msg/multi_array_layout.hpp");
    EXPECT_EQ(header_of("astra::demo::strings::String"), "astra/demo/strings/string.hpp");
    EXPECT_EQ(header_of("aos::status::msg::StatusSnapshot"), "aos/status/msg/status_snapshot.hpp");
    // No namespace at all (a fixture may declare one): the file lands in the root.
    EXPECT_EQ(header_of("Loose"), "loose.hpp");
}
