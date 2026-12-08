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
 * @date    2026-12-07
 *****************************************************************************/

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <fstream>
#include <sstream>
#include <string>
#include <type_traits>
#include <vector>

#include <dds/ddsc/dds_public_impl.h>

#include "astra/typesupport/idl_type_support.hpp"
namespace
{

    using astra::typesupport::TypeDescriptor;
    using astra::typesupport::TypeSupport;

    std::string read_text_file(const std::string& path)
    {
        std::ifstream stream(path);
        std::ostringstream text;
        text << stream.rdbuf();
        return text.str();
    }

    std::size_t count_of(const std::string& text, const std::string& needle)
    {
        std::size_t count = 0;
        for (std::size_t at = text.find(needle); at != std::string::npos; at = text.find(needle, at + needle.size()))
        {
            ++count;
        }
        return count;
    }

    template <typename Message>
    std::vector<std::uint8_t> serialize(const Message& message, const TypeDescriptor& descriptor)
    {
        TypeSupport<Message> support(descriptor);
        std::vector<std::uint8_t> bytes;
        EXPECT_TRUE(support.Serialize(message, &bytes)) << "cannot serialize " << descriptor.full_name;
        return bytes;
    }

    template <typename Message>
    bool deserialize(const std::vector<std::uint8_t>& bytes, const TypeDescriptor& descriptor, Message* message)
    {
        TypeSupport<Message> support(descriptor);
        return support.Deserialize(bytes.data(), bytes.size(), message);
    }

} // namespace

#include "builtin_interfaces/msg/duration.hpp"
#include "geometry_msgs/msg/transform.hpp"
#include "geometry_msgs/msg/twist.hpp"
#include "std_msgs/msg/header.hpp"
#include "trajectory_msgs/msg/joint_trajectory.hpp"
#include "trajectory_msgs/msg/joint_trajectory_point.hpp"
#include "trajectory_msgs/msg/multi_dof_joint_trajectory.hpp"
#include "trajectory_msgs/msg/multi_dof_joint_trajectory_point.hpp"

// The nested types of JointTrajectory are the imported std_msgs/builtin_interfaces ones and
// its own points, not copies.
static_assert(std::is_same<decltype(trajectory_msgs::msg::JointTrajectory::header), std_msgs::msg::Header>::value,
              "JointTrajectory::header must be the imported std_msgs::msg::Header");
static_assert(std::is_same<decltype(trajectory_msgs::msg::JointTrajectory::points),
                           std::vector<trajectory_msgs::msg::JointTrajectoryPoint>>::value,
              "JointTrajectory::points must be a sequence of trajectory_msgs::msg::JointTrajectoryPoint");
static_assert(std::is_same<decltype(trajectory_msgs::msg::JointTrajectoryPoint::time_from_start),
                           builtin_interfaces::msg::Duration>::value,
              "JointTrajectoryPoint::time_from_start must be the imported builtin_interfaces::msg::Duration");
static_assert(std::is_same<decltype(trajectory_msgs::msg::MultiDOFJointTrajectoryPoint::transforms),
                           std::vector<geometry_msgs::msg::Transform>>::value,
              "MultiDOFJointTrajectoryPoint::transforms must be a sequence of geometry_msgs::msg::Transform");

// The four messages of trajectory_msgs.
static const char* const kMessageTypes[] = {"trajectory_msgs::msg::JointTrajectory",
                                            "trajectory_msgs::msg::JointTrajectoryPoint",
                                            "trajectory_msgs::msg::MultiDOFJointTrajectory",
                                            "trajectory_msgs::msg::MultiDOFJointTrajectoryPoint"};

TEST(TrajectoryMsgsJointTrajectory, RoundTripsTheHeaderAndTheSequenceOfPoints)
{
    trajectory_msgs::msg::JointTrajectory written;
    written.header.stamp.sec = 11;
    written.header.stamp.nanosec = 250U;
    written.header.frame_id = "base_link";
    written.joint_names = {"shoulder_pan_joint", "elbow_joint"};
    written.points.resize(2);
    written.points[0].positions = {0.5, -1.25};
    written.points[0].velocities = {0.0, 0.1};
    written.points[0].effort = {3.5, 4.5};
    written.points[0].time_from_start.sec = 1;
    written.points[0].time_from_start.nanosec = 500000000U;
    written.points[1].positions = {1.0, -2.5};
    written.points[1].accelerations = {0.25, 0.5};
    written.points[1].time_from_start.sec = 3;

    const std::vector<std::uint8_t> bytes = serialize(written, trajectory_msgs::msg::JointTrajectory_descriptor);
    ASSERT_FALSE(bytes.empty());

    trajectory_msgs::msg::JointTrajectory read;
    ASSERT_TRUE(deserialize(bytes, trajectory_msgs::msg::JointTrajectory_descriptor, &read));
    EXPECT_EQ(read.header.stamp.sec, written.header.stamp.sec);
    EXPECT_EQ(read.header.stamp.nanosec, written.header.stamp.nanosec);
    EXPECT_EQ(read.header.frame_id, written.header.frame_id);
    ASSERT_EQ(read.joint_names.size(), written.joint_names.size());
    for (std::size_t index = 0; index < read.joint_names.size(); ++index)
    {
        EXPECT_EQ(read.joint_names[index], written.joint_names[index]) << "joint_names[" << index << "]";
    }
    ASSERT_EQ(read.points.size(), written.points.size());
    for (std::size_t index = 0; index < read.points.size(); ++index)
    {
        EXPECT_EQ(read.points[index].positions, written.points[index].positions) << "points[" << index << "]";
        EXPECT_EQ(read.points[index].velocities, written.points[index].velocities) << "points[" << index << "]";
        EXPECT_EQ(read.points[index].accelerations, written.points[index].accelerations) << "points[" << index << "]";
        EXPECT_EQ(read.points[index].effort, written.points[index].effort) << "points[" << index << "]";
        EXPECT_EQ(read.points[index].time_from_start.sec, written.points[index].time_from_start.sec);
        EXPECT_EQ(read.points[index].time_from_start.nanosec, written.points[index].time_from_start.nanosec);
    }
}

TEST(TrajectoryMsgsMultiDOF, RoundTripsTheImportedGeometryTransformsAndTwists)
{
    trajectory_msgs::msg::MultiDOFJointTrajectoryPoint written;
    written.transforms.resize(1);
    written.transforms[0].translation.z = 1.5;
    written.transforms[0].rotation.w = 1.0;
    written.velocities.resize(1);
    written.velocities[0].linear.x = 0.25;
    written.accelerations.resize(1);
    written.accelerations[0].angular.z = -0.125;
    written.time_from_start.sec = 2;
    written.time_from_start.nanosec = 125U;

    const std::vector<std::uint8_t> bytes =
        serialize(written, trajectory_msgs::msg::MultiDOFJointTrajectoryPoint_descriptor);
    ASSERT_FALSE(bytes.empty());

    trajectory_msgs::msg::MultiDOFJointTrajectoryPoint read;
    ASSERT_TRUE(deserialize(bytes, trajectory_msgs::msg::MultiDOFJointTrajectoryPoint_descriptor, &read));
    ASSERT_EQ(read.transforms.size(), written.transforms.size());
    EXPECT_EQ(read.transforms[0].translation.z, written.transforms[0].translation.z);
    EXPECT_EQ(read.transforms[0].rotation.w, written.transforms[0].rotation.w);
    ASSERT_EQ(read.velocities.size(), written.velocities.size());
    EXPECT_EQ(read.velocities[0].linear.x, written.velocities[0].linear.x);
    ASSERT_EQ(read.accelerations.size(), written.accelerations.size());
    EXPECT_EQ(read.accelerations[0].angular.z, written.accelerations[0].angular.z);
    EXPECT_EQ(read.time_from_start.sec, written.time_from_start.sec);
    EXPECT_EQ(read.time_from_start.nanosec, written.time_from_start.nanosec);
}

TEST(TrajectoryMsgsJointTrajectory, TheDdsDescriptorNamesTheRos2Type)
{
    TypeSupport<trajectory_msgs::msg::JointTrajectory> trajectory(trajectory_msgs::msg::JointTrajectory_descriptor);
    ASSERT_NE(trajectory.DdsDescriptor(), nullptr);
    EXPECT_EQ(trajectory.DdsDescriptor(), &trajectory_msgs::msg::trajectory_msgs_msg_JointTrajectory_desc);
    EXPECT_STREQ(trajectory.DdsDescriptor()->m_typename, "trajectory_msgs::msg::JointTrajectory");
    EXPECT_STREQ(trajectory.TypeName(), "trajectory_msgs::msg::JointTrajectory");
}

TEST(TrajectoryMsgsPackage, TheRegistryListsExactlyTheFourTypesOfThisPackage)
{
    const std::string registry = read_text_file(ASTRA_TRAJECTORY_MSGS_REGISTRY);
    ASSERT_FALSE(registry.empty()) << "cannot read " << ASTRA_TRAJECTORY_MSGS_REGISTRY;
    EXPECT_EQ(count_of(registry, "\"trajectory_msgs::msg::"), sizeof(kMessageTypes) / sizeof(kMessageTypes[0]));
    for (const char* type : kMessageTypes)
    {
        EXPECT_NE(registry.find(std::string("\"") + type + "\""), std::string::npos)
            << "the registry does not describe " << type;
    }
    EXPECT_EQ(count_of(registry, "\"std_msgs::msg::"), 0U);
    EXPECT_EQ(count_of(registry, "\"geometry_msgs::msg::"), 0U);
    EXPECT_EQ(count_of(registry, "\"sensor_msgs::msg::"), 0U);
    EXPECT_EQ(count_of(registry, "\"builtin_interfaces::msg::"), 0U);
}
