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

#include "builtin_interfaces/msg/time.hpp"
#include "std_msgs/msg/header.hpp"
#include "std_msgs/msg/multi_array_dimension.hpp"
#include "std_msgs/msg/multi_array_layout.hpp"

// Header carries the Time of the imported package, not a copy of it.
static_assert(std::is_same<decltype(std_msgs::msg::Header::stamp), builtin_interfaces::msg::Time>::value,
              "Header::stamp must be the imported builtin_interfaces::msg::Time");

// The 30 messages of the package; ten of them are written with the IDL identifier escape
// in the .idl and lose the underscore in the emitted name, so every entry is the ROS 2 name.
static const char* const kMessageTypes[] = {
    "std_msgs::msg::Bool",           "std_msgs::msg::Byte",          "std_msgs::msg::ByteMultiArray",
    "std_msgs::msg::Char",           "std_msgs::msg::ColorRGBA",     "std_msgs::msg::Empty",
    "std_msgs::msg::Float32",        "std_msgs::msg::Float32MultiArray", "std_msgs::msg::Float64",
    "std_msgs::msg::Float64MultiArray", "std_msgs::msg::Header",     "std_msgs::msg::Int8",
    "std_msgs::msg::Int8MultiArray", "std_msgs::msg::Int16",        "std_msgs::msg::Int16MultiArray",
    "std_msgs::msg::Int32",          "std_msgs::msg::Int32MultiArray", "std_msgs::msg::Int64",
    "std_msgs::msg::Int64MultiArray", "std_msgs::msg::MultiArrayDimension",
    "std_msgs::msg::MultiArrayLayout", "std_msgs::msg::String",     "std_msgs::msg::UInt8",
    "std_msgs::msg::UInt8MultiArray", "std_msgs::msg::UInt16",      "std_msgs::msg::UInt16MultiArray",
    "std_msgs::msg::UInt32",         "std_msgs::msg::UInt32MultiArray", "std_msgs::msg::UInt64",
    "std_msgs::msg::UInt64MultiArray"};

TEST(StdMsgsHeader, RoundTripsEveryFieldIncludingTheImportedTime)
{
    std_msgs::msg::Header written;
    written.stamp.sec = -2;
    written.stamp.nanosec = 300000000U;
    written.frame_id = "base_link";

    const std::vector<std::uint8_t> bytes = serialize(written, std_msgs::msg::Header_descriptor);
    ASSERT_FALSE(bytes.empty());

    std_msgs::msg::Header read;
    ASSERT_TRUE(deserialize(bytes, std_msgs::msg::Header_descriptor, &read));
    EXPECT_EQ(read.stamp.sec, written.stamp.sec);
    EXPECT_EQ(read.stamp.nanosec, written.stamp.nanosec);
    EXPECT_EQ(read.frame_id, written.frame_id);
}

TEST(StdMsgsMultiArrayLayout, RoundTripsItsNestedStructSequenceAndOffset)
{
    std_msgs::msg::MultiArrayLayout written;
    written.dim.resize(2);
    written.dim[0].label = "height";
    written.dim[0].size = 480U;
    written.dim[0].stride = 921600U;
    written.dim[1].label = "width";
    written.dim[1].size = 640U;
    written.dim[1].stride = 1920U;
    written.data_offset = 4U;

    const std::vector<std::uint8_t> bytes = serialize(written, std_msgs::msg::MultiArrayLayout_descriptor);
    std_msgs::msg::MultiArrayLayout read;
    ASSERT_TRUE(deserialize(bytes, std_msgs::msg::MultiArrayLayout_descriptor, &read));
    ASSERT_EQ(read.dim.size(), written.dim.size());
    for (std::size_t index = 0; index < read.dim.size(); ++index)
    {
        EXPECT_EQ(read.dim[index].label, written.dim[index].label) << "dim[" << index << "].label";
        EXPECT_EQ(read.dim[index].size, written.dim[index].size) << "dim[" << index << "].size";
        EXPECT_EQ(read.dim[index].stride, written.dim[index].stride) << "dim[" << index << "].stride";
    }
    EXPECT_EQ(read.data_offset, written.data_offset);
}

TEST(StdMsgsHeader, TheDdsDescriptorNamesTheRos2Type)
{
    TypeSupport<std_msgs::msg::Header> header(std_msgs::msg::Header_descriptor);
    ASSERT_NE(header.DdsDescriptor(), nullptr);
    EXPECT_EQ(header.DdsDescriptor(), &std_msgs::msg::std_msgs_msg_Header_desc);
    EXPECT_STREQ(header.DdsDescriptor()->m_typename, "std_msgs::msg::Header");
    EXPECT_STREQ(header.TypeName(), "std_msgs::msg::Header");
}

TEST(StdMsgsPackage, TheRegistryListsExactlyTheThirtyTypesOfThisPackage)
{
    const std::string registry = read_text_file(ASTRA_STD_MSGS_REGISTRY);
    ASSERT_FALSE(registry.empty()) << "cannot read " << ASTRA_STD_MSGS_REGISTRY;
    EXPECT_EQ(count_of(registry, "\"std_msgs::msg::"), sizeof(kMessageTypes) / sizeof(kMessageTypes[0]));
    for (const char* type : kMessageTypes)
    {
        EXPECT_NE(registry.find(std::string("\"") + type + "\""), std::string::npos)
            << "the registry does not describe " << type;
    }
    // The registry of a package describes the types its own inputs declare: the Time of
    // Header's import belongs to builtin_interfaces.
    EXPECT_EQ(count_of(registry, "\"builtin_interfaces::msg::"), 0U);
}
