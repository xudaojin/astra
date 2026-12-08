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

#include "geometry_msgs/msg/pose_with_covariance.hpp"
#include "geometry_msgs/msg/twist_with_covariance.hpp"
#include "nav_msgs/msg/odometry.hpp"
#include "nav_msgs/msg/path.hpp"
#include "std_msgs/msg/header.hpp"

// The nested types of Odometry are the imported geometry_msgs ones, not copies.
static_assert(std::is_same<decltype(nav_msgs::msg::Odometry::pose), geometry_msgs::msg::PoseWithCovariance>::value,
              "Odometry::pose must be the imported geometry_msgs::msg::PoseWithCovariance");
static_assert(std::is_same<decltype(nav_msgs::msg::Odometry::twist), geometry_msgs::msg::TwistWithCovariance>::value,
              "Odometry::twist must be the imported geometry_msgs::msg::TwistWithCovariance");
static_assert(std::is_same<decltype(nav_msgs::msg::Odometry::header), std_msgs::msg::Header>::value,
              "Odometry::header must be the imported std_msgs::msg::Header");

// The eight messages of nav_msgs.
static const char* const kMessageTypes[] = {
    "nav_msgs::msg::Goals",      "nav_msgs::msg::GridCells",   "nav_msgs::msg::MapMetaData",
    "nav_msgs::msg::OccupancyGrid", "nav_msgs::msg::Odometry", "nav_msgs::msg::Path",
    "nav_msgs::msg::Trajectory", "nav_msgs::msg::TrajectoryPoint"};

TEST(NavMsgsOdometry, RoundTripsTheNestedHeaderPoseAndTwist)
{
    nav_msgs::msg::Odometry written;
    written.header.stamp.sec = 42;
    written.header.stamp.nanosec = 1000U;
    written.header.frame_id = "odom";
    written.child_frame_id = "base_link";
    written.pose.pose.position.x = 3.5;
    written.pose.pose.orientation.w = 1.0;
    written.pose.covariance[0] = 0.25;
    written.pose.covariance[35] = 1.5;
    written.twist.twist.linear.x = 1.25;
    written.twist.twist.angular.z = -0.5;
    written.twist.covariance[7] = 0.75;

    const std::vector<std::uint8_t> bytes = serialize(written, nav_msgs::msg::Odometry_descriptor);
    ASSERT_FALSE(bytes.empty());

    nav_msgs::msg::Odometry read;
    ASSERT_TRUE(deserialize(bytes, nav_msgs::msg::Odometry_descriptor, &read));
    EXPECT_EQ(read.header.stamp.sec, written.header.stamp.sec);
    EXPECT_EQ(read.header.stamp.nanosec, written.header.stamp.nanosec);
    EXPECT_EQ(read.header.frame_id, written.header.frame_id);
    EXPECT_EQ(read.child_frame_id, written.child_frame_id);
    EXPECT_EQ(read.pose.pose.position.x, written.pose.pose.position.x);
    EXPECT_EQ(read.pose.pose.orientation.w, written.pose.pose.orientation.w);
    EXPECT_EQ(read.pose.covariance[0], written.pose.covariance[0]);
    EXPECT_EQ(read.pose.covariance[35], written.pose.covariance[35]);
    EXPECT_EQ(read.twist.twist.linear.x, written.twist.twist.linear.x);
    EXPECT_EQ(read.twist.twist.angular.z, written.twist.twist.angular.z);
    EXPECT_EQ(read.twist.covariance[7], written.twist.covariance[7]);
}

TEST(NavMsgsPath, RoundTripsASequenceOfStampedImportedTypes)
{
    nav_msgs::msg::Path written;
    written.header.frame_id = "map";
    written.poses.resize(2);
    written.poses[0].header.frame_id = "map";
    written.poses[0].pose.position.y = 2.0;
    written.poses[1].pose.position.y = 4.0;

    const std::vector<std::uint8_t> bytes = serialize(written, nav_msgs::msg::Path_descriptor);
    nav_msgs::msg::Path read;
    ASSERT_TRUE(deserialize(bytes, nav_msgs::msg::Path_descriptor, &read));
    EXPECT_EQ(read.header.frame_id, written.header.frame_id);
    ASSERT_EQ(read.poses.size(), written.poses.size());
    for (std::size_t index = 0; index < read.poses.size(); ++index)
    {
        EXPECT_EQ(read.poses[index].header.frame_id, written.poses[index].header.frame_id);
        EXPECT_EQ(read.poses[index].pose.position.y, written.poses[index].pose.position.y)
            << "poses[" << index << "]";
    }
}

TEST(NavMsgsOdometry, TheDdsDescriptorNamesTheRos2Type)
{
    TypeSupport<nav_msgs::msg::Odometry> odometry(nav_msgs::msg::Odometry_descriptor);
    ASSERT_NE(odometry.DdsDescriptor(), nullptr);
    EXPECT_EQ(odometry.DdsDescriptor(), &nav_msgs::msg::nav_msgs_msg_Odometry_desc);
    EXPECT_STREQ(odometry.DdsDescriptor()->m_typename, "nav_msgs::msg::Odometry");
    EXPECT_STREQ(odometry.TypeName(), "nav_msgs::msg::Odometry");
}

TEST(NavMsgsPackage, TheRegistryListsExactlyTheEightTypesOfThisPackage)
{
    const std::string registry = read_text_file(ASTRA_NAV_MSGS_REGISTRY);
    ASSERT_FALSE(registry.empty()) << "cannot read " << ASTRA_NAV_MSGS_REGISTRY;
    EXPECT_EQ(count_of(registry, "\"nav_msgs::msg::"), sizeof(kMessageTypes) / sizeof(kMessageTypes[0]));
    for (const char* type : kMessageTypes)
    {
        EXPECT_NE(registry.find(std::string("\"") + type + "\""), std::string::npos)
            << "the registry does not describe " << type;
    }
    EXPECT_EQ(count_of(registry, "\"std_msgs::msg::"), 0U);
    EXPECT_EQ(count_of(registry, "\"geometry_msgs::msg::"), 0U);
    EXPECT_EQ(count_of(registry, "\"builtin_interfaces::msg::"), 0U);
}
