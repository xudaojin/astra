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

#include "sensor_msgs/msg/image.hpp"
#include "std_msgs/msg/header.hpp"
#include "stereo_msgs/msg/disparity_image.hpp"

// The nested types of DisparityImage are the imported sensor_msgs/std_msgs ones, not copies.
static_assert(std::is_same<decltype(stereo_msgs::msg::DisparityImage::header), std_msgs::msg::Header>::value,
              "DisparityImage::header must be the imported std_msgs::msg::Header");
static_assert(std::is_same<decltype(stereo_msgs::msg::DisparityImage::image), sensor_msgs::msg::Image>::value,
              "DisparityImage::image must be the imported sensor_msgs::msg::Image");
static_assert(std::is_same<decltype(stereo_msgs::msg::DisparityImage::valid_window),
                           sensor_msgs::msg::RegionOfInterest>::value,
              "DisparityImage::valid_window must be the imported sensor_msgs::msg::RegionOfInterest");

// The one message of stereo_msgs.
static const char* const kMessageTypes[] = {"stereo_msgs::msg::DisparityImage"};

TEST(StereoMsgsDisparityImage, RoundTripsTheNestedHeaderAndSensorImage)
{
    stereo_msgs::msg::DisparityImage written;
    written.header.stamp.sec = 7;
    written.header.stamp.nanosec = 500U;
    written.header.frame_id = "left_camera";
    written.image.header.frame_id = "left_camera";
    written.image.height = 1;
    written.image.width = 3;
    written.image.encoding = "32FC1";
    written.image.is_bigendian = 0;
    written.image.step = 12;
    written.image.data = {0x00U, 0x00U, 0x80U, 0x3fU, 0x00U, 0x00U, 0x00U, 0x40U, 0x00U, 0x00U, 0x40U, 0x40U};
    written.valid_window.x_offset = 0;
    written.valid_window.y_offset = 0;
    written.valid_window.height = 1;
    written.valid_window.width = 3;
    written.valid_window.do_rectify = 1;
    written.f = 320.5F;
    written.t = 0.12F;
    written.min_disparity = 1.5F;
    written.max_disparity = 100.0F;
    written.delta_d = 0.25F;

    const std::vector<std::uint8_t> bytes = serialize(written, stereo_msgs::msg::DisparityImage_descriptor);
    ASSERT_FALSE(bytes.empty());

    stereo_msgs::msg::DisparityImage read;
    ASSERT_TRUE(deserialize(bytes, stereo_msgs::msg::DisparityImage_descriptor, &read));
    EXPECT_EQ(read.header.stamp.sec, written.header.stamp.sec);
    EXPECT_EQ(read.header.stamp.nanosec, written.header.stamp.nanosec);
    EXPECT_EQ(read.header.frame_id, written.header.frame_id);
    EXPECT_EQ(read.image.header.frame_id, written.image.header.frame_id);
    EXPECT_EQ(read.image.height, written.image.height);
    EXPECT_EQ(read.image.width, written.image.width);
    EXPECT_EQ(read.image.encoding, written.image.encoding);
    EXPECT_EQ(read.image.step, written.image.step);
    ASSERT_EQ(read.image.data.size(), written.image.data.size());
    for (std::size_t index = 0; index < read.image.data.size(); ++index)
    {
        EXPECT_EQ(read.image.data[index], written.image.data[index]) << "data[" << index << "]";
    }
    EXPECT_EQ(read.valid_window.width, written.valid_window.width);
    EXPECT_EQ(read.valid_window.do_rectify, written.valid_window.do_rectify);
    EXPECT_FLOAT_EQ(read.f, written.f);
    EXPECT_FLOAT_EQ(read.t, written.t);
    EXPECT_FLOAT_EQ(read.min_disparity, written.min_disparity);
    EXPECT_FLOAT_EQ(read.max_disparity, written.max_disparity);
    EXPECT_FLOAT_EQ(read.delta_d, written.delta_d);
}

TEST(StereoMsgsDisparityImage, TheDdsDescriptorNamesTheRos2Type)
{
    TypeSupport<stereo_msgs::msg::DisparityImage> disparity(stereo_msgs::msg::DisparityImage_descriptor);
    ASSERT_NE(disparity.DdsDescriptor(), nullptr);
    EXPECT_EQ(disparity.DdsDescriptor(), &stereo_msgs::msg::stereo_msgs_msg_DisparityImage_desc);
    EXPECT_STREQ(disparity.DdsDescriptor()->m_typename, "stereo_msgs::msg::DisparityImage");
    EXPECT_STREQ(disparity.TypeName(), "stereo_msgs::msg::DisparityImage");
}

TEST(StereoMsgsPackage, TheRegistryListsExactlyTheOneTypeOfThisPackage)
{
    const std::string registry = read_text_file(ASTRA_STEREO_MSGS_REGISTRY);
    ASSERT_FALSE(registry.empty()) << "cannot read " << ASTRA_STEREO_MSGS_REGISTRY;
    EXPECT_EQ(count_of(registry, "\"stereo_msgs::msg::"), sizeof(kMessageTypes) / sizeof(kMessageTypes[0]));
    for (const char* type : kMessageTypes)
    {
        EXPECT_NE(registry.find(std::string("\"") + type + "\""), std::string::npos)
            << "the registry does not describe " << type;
    }
    EXPECT_EQ(count_of(registry, "\"std_msgs::msg::"), 0U);
    EXPECT_EQ(count_of(registry, "\"sensor_msgs::msg::"), 0U);
    EXPECT_EQ(count_of(registry, "\"geometry_msgs::msg::"), 0U);
    EXPECT_EQ(count_of(registry, "\"builtin_interfaces::msg::"), 0U);
}
