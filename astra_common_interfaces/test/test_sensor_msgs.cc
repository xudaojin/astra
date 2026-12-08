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

#include "sensor_msgs/msg/camera_info.hpp"
#include "sensor_msgs/msg/image.hpp"
#include "sensor_msgs/msg/point_cloud2.hpp"
#include "sensor_msgs/msg/point_field.hpp"
#include "std_msgs/msg/header.hpp"

static_assert(std::is_same<decltype(sensor_msgs::msg::Image::header), std_msgs::msg::Header>::value,
              "Image::header must be the imported std_msgs::msg::Header");

// The 27 messages of sensor_msgs (docs/design/astra_common_interfaces.md section 2).
static const char* const kMessageTypes[] = {
    "sensor_msgs::msg::BatteryState",   "sensor_msgs::msg::CameraInfo",
    "sensor_msgs::msg::ChannelFloat32", "sensor_msgs::msg::CompressedImage",
    "sensor_msgs::msg::FluidPressure",  "sensor_msgs::msg::Illuminance",
    "sensor_msgs::msg::Image",          "sensor_msgs::msg::Imu",
    "sensor_msgs::msg::JointState",     "sensor_msgs::msg::Joy",
    "sensor_msgs::msg::JoyFeedback",    "sensor_msgs::msg::JoyFeedbackArray",
    "sensor_msgs::msg::LaserEcho",      "sensor_msgs::msg::LaserScan",
    "sensor_msgs::msg::MagneticField",  "sensor_msgs::msg::MultiDOFJointState",
    "sensor_msgs::msg::MultiEchoLaserScan", "sensor_msgs::msg::NavSatFix",
    "sensor_msgs::msg::NavSatStatus",   "sensor_msgs::msg::PointCloud",
    "sensor_msgs::msg::PointCloud2",    "sensor_msgs::msg::PointField",
    "sensor_msgs::msg::Range",          "sensor_msgs::msg::RegionOfInterest",
    "sensor_msgs::msg::RelativeHumidity", "sensor_msgs::msg::Temperature",
    "sensor_msgs::msg::TimeReference"};

TEST(SensorMsgsImage, RoundTripsItsHeaderAndThePixelBuffer)
{
    sensor_msgs::msg::Image written;
    written.header.stamp.sec = 1234;
    written.header.stamp.nanosec = 567000000U;
    written.header.frame_id = "camera_optical_frame";
    written.height = 480U;
    written.width = 640U;
    written.encoding = "rgb8";
    written.is_bigendian = 0U;
    written.step = 1920U;
    written.data = {1U, 2U, 3U, 4U, 5U, 6U};

    const std::vector<std::uint8_t> bytes = serialize(written, sensor_msgs::msg::Image_descriptor);
    ASSERT_FALSE(bytes.empty());

    sensor_msgs::msg::Image read;
    ASSERT_TRUE(deserialize(bytes, sensor_msgs::msg::Image_descriptor, &read));
    EXPECT_EQ(read.header.stamp.sec, written.header.stamp.sec);
    EXPECT_EQ(read.header.stamp.nanosec, written.header.stamp.nanosec);
    EXPECT_EQ(read.header.frame_id, written.header.frame_id);
    EXPECT_EQ(read.height, written.height);
    EXPECT_EQ(read.width, written.width);
    EXPECT_EQ(read.encoding, written.encoding);
    EXPECT_EQ(read.is_bigendian, written.is_bigendian);
    EXPECT_EQ(read.step, written.step);
    EXPECT_EQ(read.data, written.data);
}

TEST(SensorMsgsPointCloud2, RoundTripsANestedStructSequence)
{
    sensor_msgs::msg::PointCloud2 written;
    written.header.frame_id = "lidar";
    written.height = 1U;
    written.width = 2U;
    written.point_step = 16U;
    written.row_step = 32U;
    written.is_dense = 1U;
    written.fields.resize(2);
    written.fields[0].name = "x";
    written.fields[0].offset = 0U;
    written.fields[0].datatype = 7U;
    written.fields[0].count = 1U;
    written.fields[1].name = "intensity";
    written.fields[1].offset = 8U;
    written.fields[1].datatype = 7U;
    written.fields[1].count = 1U;
    written.data = {9U, 8U, 7U};

    const std::vector<std::uint8_t> bytes = serialize(written, sensor_msgs::msg::PointCloud2_descriptor);
    sensor_msgs::msg::PointCloud2 read;
    ASSERT_TRUE(deserialize(bytes, sensor_msgs::msg::PointCloud2_descriptor, &read));
    EXPECT_EQ(read.header.frame_id, written.header.frame_id);
    ASSERT_EQ(read.fields.size(), written.fields.size());
    for (std::size_t index = 0; index < read.fields.size(); ++index)
    {
        EXPECT_EQ(read.fields[index].name, written.fields[index].name) << "fields[" << index << "]";
        EXPECT_EQ(read.fields[index].offset, written.fields[index].offset);
        EXPECT_EQ(read.fields[index].datatype, written.fields[index].datatype);
    }
    EXPECT_EQ(read.data, written.data);
}

TEST(SensorMsgsImage, TheDdsDescriptorNamesTheRos2Type)
{
    TypeSupport<sensor_msgs::msg::Image> image(sensor_msgs::msg::Image_descriptor);
    ASSERT_NE(image.DdsDescriptor(), nullptr);
    EXPECT_EQ(image.DdsDescriptor(), &sensor_msgs::msg::sensor_msgs_msg_Image_desc);
    EXPECT_STREQ(image.DdsDescriptor()->m_typename, "sensor_msgs::msg::Image");
    EXPECT_STREQ(image.TypeName(), "sensor_msgs::msg::Image");
}

TEST(SensorMsgsPackage, TheRegistryListsExactlyTheTwentySevenTypesOfThisPackage)
{
    const std::string registry = read_text_file(ASTRA_SENSOR_MSGS_REGISTRY);
    ASSERT_FALSE(registry.empty()) << "cannot read " << ASTRA_SENSOR_MSGS_REGISTRY;
    EXPECT_EQ(count_of(registry, "\"sensor_msgs::msg::"), sizeof(kMessageTypes) / sizeof(kMessageTypes[0]));
    for (const char* type : kMessageTypes)
    {
        EXPECT_NE(registry.find(std::string("\"") + type + "\""), std::string::npos)
            << "the registry does not describe " << type;
    }
    EXPECT_EQ(count_of(registry, "\"std_msgs::msg::"), 0U);
    EXPECT_EQ(count_of(registry, "\"geometry_msgs::msg::"), 0U);
}
