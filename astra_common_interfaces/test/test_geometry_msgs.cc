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

#include "geometry_msgs/msg/accel.hpp"
#include "geometry_msgs/msg/point.hpp"
#include "geometry_msgs/msg/pose.hpp"
#include "geometry_msgs/msg/pose_array.hpp"
#include "geometry_msgs/msg/pose_with_covariance.hpp"
#include "geometry_msgs/msg/quaternion.hpp"
#include "std_msgs/msg/header.hpp"

// The nested types are the imported ones, not copies of them.
static_assert(std::is_same<decltype(geometry_msgs::msg::Pose::position), geometry_msgs::msg::Point>::value,
              "Pose::position must be geometry_msgs::msg::Point");
static_assert(std::is_same<decltype(geometry_msgs::msg::PoseWithCovariance::covariance),
                           std::array<double, 36>>::value,
              "the fixed size array of ROS 2 must stay std::array<double, 36>");
static_assert(std::is_same<decltype(geometry_msgs::msg::PoseArray::header), std_msgs::msg::Header>::value,
              "PoseArray::header must be the imported std_msgs::msg::Header");

// The 33 messages of geometry_msgs.
static const char* const kMessageTypes[] = {
    "geometry_msgs::msg::Accel",         "geometry_msgs::msg::AccelStamped",
    "geometry_msgs::msg::AccelWithCovariance", "geometry_msgs::msg::AccelWithCovarianceStamped",
    "geometry_msgs::msg::Inertia",       "geometry_msgs::msg::InertiaStamped",
    "geometry_msgs::msg::Point",         "geometry_msgs::msg::Point32",
    "geometry_msgs::msg::PointStamped",  "geometry_msgs::msg::Polygon",
    "geometry_msgs::msg::PolygonInstance", "geometry_msgs::msg::PolygonInstanceStamped",
    "geometry_msgs::msg::PolygonStamped", "geometry_msgs::msg::Pose",
    "geometry_msgs::msg::Pose2D",        "geometry_msgs::msg::PoseArray",
    "geometry_msgs::msg::PoseStamped",   "geometry_msgs::msg::PoseWithCovariance",
    "geometry_msgs::msg::PoseWithCovarianceStamped", "geometry_msgs::msg::Quaternion",
    "geometry_msgs::msg::QuaternionStamped", "geometry_msgs::msg::Transform",
    "geometry_msgs::msg::TransformStamped", "geometry_msgs::msg::Twist",
    "geometry_msgs::msg::TwistStamped",  "geometry_msgs::msg::TwistWithCovariance",
    "geometry_msgs::msg::TwistWithCovarianceStamped", "geometry_msgs::msg::Vector3",
    "geometry_msgs::msg::Vector3Stamped", "geometry_msgs::msg::VelocityStamped",
    "geometry_msgs::msg::VelocityWithCovarianceStamped", "geometry_msgs::msg::Wrench",
    "geometry_msgs::msg::WrenchStamped"};

TEST(GeometryMsgsPoseWithCovariance, RoundTripsTheNestedPoseAndTheFixedSizeArray)
{
    geometry_msgs::msg::PoseWithCovariance written;
    written.pose.position.x = 1.5;
    written.pose.position.y = -2.5;
    written.pose.position.z = 3.25;
    written.pose.orientation.x = 0.0;
    written.pose.orientation.y = 0.0;
    written.pose.orientation.z = 0.7071;
    written.pose.orientation.w = 0.7071;
    for (std::size_t index = 0; index < written.covariance.size(); ++index)
    {
        written.covariance[index] = static_cast<double>(index) * 0.5;
    }

    const std::vector<std::uint8_t> bytes =
        serialize(written, geometry_msgs::msg::PoseWithCovariance_descriptor);
    ASSERT_FALSE(bytes.empty());

    geometry_msgs::msg::PoseWithCovariance read;
    ASSERT_TRUE(deserialize(bytes, geometry_msgs::msg::PoseWithCovariance_descriptor, &read));
    EXPECT_EQ(read.pose.position.x, written.pose.position.x);
    EXPECT_EQ(read.pose.position.y, written.pose.position.y);
    EXPECT_EQ(read.pose.position.z, written.pose.position.z);
    EXPECT_EQ(read.pose.orientation.z, written.pose.orientation.z);
    EXPECT_EQ(read.pose.orientation.w, written.pose.orientation.w);
    for (std::size_t index = 0; index < read.covariance.size(); ++index)
    {
        EXPECT_EQ(read.covariance[index], written.covariance[index]) << "covariance[" << index << "]";
    }
}

TEST(GeometryMsgsPoseArray, RoundTripsASequenceOfStampedNestedTypes)
{
    geometry_msgs::msg::PoseArray written;
    written.header.frame_id = "map";
    written.header.stamp.sec = 4;
    written.header.stamp.nanosec = 500U;
    written.poses.resize(3);
    for (std::size_t index = 0; index < written.poses.size(); ++index)
    {
        written.poses[index].position.x = static_cast<double>(index);
        written.poses[index].orientation.w = 1.0;
    }

    const std::vector<std::uint8_t> bytes = serialize(written, geometry_msgs::msg::PoseArray_descriptor);
    geometry_msgs::msg::PoseArray read;
    ASSERT_TRUE(deserialize(bytes, geometry_msgs::msg::PoseArray_descriptor, &read));
    EXPECT_EQ(read.header.frame_id, written.header.frame_id);
    EXPECT_EQ(read.header.stamp.sec, written.header.stamp.sec);
    ASSERT_EQ(read.poses.size(), written.poses.size());
    for (std::size_t index = 0; index < read.poses.size(); ++index)
    {
        EXPECT_EQ(read.poses[index].position.x, written.poses[index].position.x) << "poses[" << index << "]";
        EXPECT_EQ(read.poses[index].orientation.w, written.poses[index].orientation.w);
    }
}

TEST(GeometryMsgsPose, TheDdsDescriptorNamesTheRos2Type)
{
    TypeSupport<geometry_msgs::msg::Pose> pose(geometry_msgs::msg::Pose_descriptor);
    ASSERT_NE(pose.DdsDescriptor(), nullptr);
    EXPECT_EQ(pose.DdsDescriptor(), &geometry_msgs::msg::geometry_msgs_msg_Pose_desc);
    EXPECT_STREQ(pose.DdsDescriptor()->m_typename, "geometry_msgs::msg::Pose");
    EXPECT_STREQ(pose.TypeName(), "geometry_msgs::msg::Pose");
}

TEST(GeometryMsgsPackage, TheRegistryListsExactlyTheThirtyThreeTypesOfThisPackage)
{
    const std::string registry = read_text_file(ASTRA_GEOMETRY_MSGS_REGISTRY);
    ASSERT_FALSE(registry.empty()) << "cannot read " << ASTRA_GEOMETRY_MSGS_REGISTRY;
    EXPECT_EQ(count_of(registry, "\"geometry_msgs::msg::"), sizeof(kMessageTypes) / sizeof(kMessageTypes[0]));
    for (const char* type : kMessageTypes)
    {
        EXPECT_NE(registry.find(std::string("\"") + type + "\""), std::string::npos)
            << "the registry does not describe " << type;
    }
    // Header and Time come in through #include; they belong to the packages that declare them.
    EXPECT_EQ(count_of(registry, "\"std_msgs::msg::"), 0U);
    EXPECT_EQ(count_of(registry, "\"builtin_interfaces::msg::"), 0U);
}
