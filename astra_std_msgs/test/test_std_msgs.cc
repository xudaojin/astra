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

#include "astra/std_msgs/package.hpp"
#include "astra/typesupport/idl_type_support.hpp"
#include "astra_builtin_interfaces_msg_Time.hpp"
#include "astra_std_msgs_msg_Header.hpp"
#include "astra_std_msgs_msg_MultiArrayDimension.hpp"
#include "astra_std_msgs_msg_MultiArrayLayout.hpp"

// The package as it is installed: the round trip of its two structural types, the DDS type
// name idlc produced for them, and the type registry the install ships
// (docs/design/astra_std_msgs.md section 6).

namespace
{

    using astra::typesupport::TypeDescriptor;
    using astra::typesupport::TypeSupport;

    constexpr const char kHeaderTypeName[] = "astra_std_msgs::msg::Header";
    constexpr const char kLayoutTypeName[] = "astra_std_msgs::msg::MultiArrayLayout";

    /// Header carries the Time of the imported package, not a copy of it.
    static_assert(std::is_same<decltype(astra_std_msgs::msg::Header::stamp),
                               astra_builtin_interfaces::msg::Time>::value,
                  "Header::stamp must be the imported astra_builtin_interfaces::msg::Time");

    /// The 30 messages of the package in the Astra spelling (idl/std_msgs.idl). Ten of them
    /// are written with the IDL identifier escape in the .idl and lose the underscore in the
    /// emitted name, so every entry here is the ROS 2 name.
    constexpr const char* kMessageTypes[] = {
        "astra_std_msgs::msg::Bool",
        "astra_std_msgs::msg::Byte",
        "astra_std_msgs::msg::ByteMultiArray",
        "astra_std_msgs::msg::Char",
        "astra_std_msgs::msg::ColorRGBA",
        "astra_std_msgs::msg::Empty",
        "astra_std_msgs::msg::Float32",
        "astra_std_msgs::msg::Float32MultiArray",
        "astra_std_msgs::msg::Float64",
        "astra_std_msgs::msg::Float64MultiArray",
        "astra_std_msgs::msg::Header",
        "astra_std_msgs::msg::Int8",
        "astra_std_msgs::msg::Int8MultiArray",
        "astra_std_msgs::msg::Int16",
        "astra_std_msgs::msg::Int16MultiArray",
        "astra_std_msgs::msg::Int32",
        "astra_std_msgs::msg::Int32MultiArray",
        "astra_std_msgs::msg::Int64",
        "astra_std_msgs::msg::Int64MultiArray",
        "astra_std_msgs::msg::MultiArrayDimension",
        "astra_std_msgs::msg::MultiArrayLayout",
        "astra_std_msgs::msg::String",
        "astra_std_msgs::msg::UInt8",
        "astra_std_msgs::msg::UInt8MultiArray",
        "astra_std_msgs::msg::UInt16",
        "astra_std_msgs::msg::UInt16MultiArray",
        "astra_std_msgs::msg::UInt32",
        "astra_std_msgs::msg::UInt32MultiArray",
        "astra_std_msgs::msg::UInt64",
        "astra_std_msgs::msg::UInt64MultiArray",
    };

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

TEST(StdMsgsHeader, RoundTripsEveryFieldIncludingTheImportedTime)
{
    astra_std_msgs::msg::Header written;
    written.stamp.sec = -2;
    written.stamp.nanosec = 300000000U;
    written.frame_id = "base_link";

    const std::vector<std::uint8_t> bytes =
        serialize(written, astra_std_msgs::msg::Header_descriptor);
    ASSERT_FALSE(bytes.empty());

    astra_std_msgs::msg::Header read;
    ASSERT_TRUE(deserialize(bytes, astra_std_msgs::msg::Header_descriptor, &read));
    EXPECT_EQ(read.stamp.sec, written.stamp.sec);
    EXPECT_EQ(read.stamp.nanosec, written.stamp.nanosec);
    EXPECT_EQ(read.frame_id, written.frame_id);
}

TEST(StdMsgsMultiArrayLayout, RoundTripsItsNestedStructSequenceAndOffset)
{
    astra_std_msgs::msg::MultiArrayLayout written;
    written.dim.resize(2);
    written.dim[0].label = "height";
    written.dim[0].size = 480U;
    written.dim[0].stride = 921600U;
    written.dim[1].label = "width";
    written.dim[1].size = 640U;
    written.dim[1].stride = 1920U;
    written.data_offset = 4U;

    const std::vector<std::uint8_t> bytes =
        serialize(written, astra_std_msgs::msg::MultiArrayLayout_descriptor);
    ASSERT_FALSE(bytes.empty());

    astra_std_msgs::msg::MultiArrayLayout read;
    ASSERT_TRUE(deserialize(bytes, astra_std_msgs::msg::MultiArrayLayout_descriptor, &read));
    ASSERT_EQ(read.dim.size(), written.dim.size());
    for (std::size_t index = 0; index < read.dim.size(); ++index)
    {
        EXPECT_EQ(read.dim[index].label, written.dim[index].label) << "dim[" << index << "].label";
        EXPECT_EQ(read.dim[index].size, written.dim[index].size) << "dim[" << index << "].size";
        EXPECT_EQ(read.dim[index].stride, written.dim[index].stride) << "dim[" << index << "].stride";
    }
    EXPECT_EQ(read.data_offset, written.data_offset);
}

TEST(StdMsgsHeader, TheDdsDescriptorNamesTheIdlType)
{
    TypeSupport<astra_std_msgs::msg::Header> header(astra_std_msgs::msg::Header_descriptor);
    ASSERT_NE(header.DdsDescriptor(), nullptr);
    // The C symbol is what the DDS backends register, so a match pins the flattened name
    // the generator computed to the one idlc actually emitted.
    // The generated header declares the C symbol inside the IDL namespace (it carries
    // C linkage, so the symbol itself is the global one idlc emitted).
    EXPECT_EQ(header.DdsDescriptor(), &astra_std_msgs::msg::astra_std_msgs_msg_Header_desc);
    EXPECT_STREQ(header.DdsDescriptor()->m_typename, kHeaderTypeName);
    EXPECT_STREQ(header.TypeName(), kHeaderTypeName);

    TypeSupport<astra_std_msgs::msg::MultiArrayLayout> layout(astra_std_msgs::msg::MultiArrayLayout_descriptor);
    ASSERT_NE(layout.DdsDescriptor(), nullptr);
    EXPECT_EQ(layout.DdsDescriptor(), &astra_std_msgs::msg::astra_std_msgs_msg_MultiArrayLayout_desc);
    EXPECT_STREQ(layout.DdsDescriptor()->m_typename, kLayoutTypeName);
}

TEST(StdMsgsPackage, TheRegistryListsEveryMessageThisPackageDeclares)
{
    const std::string registry = read_text_file(ASTRA_STD_MSGS_REGISTRY);
    ASSERT_FALSE(registry.empty()) << "cannot read " << ASTRA_STD_MSGS_REGISTRY;
    EXPECT_NE(registry.find("\"schema_version\""), std::string::npos);

    // Every message of the package, and the count of them: docs/design/astra_std_msgs.md
    // section 2 is the authority for the 30.
    EXPECT_EQ(count_of(registry, "\"astra_std_msgs::msg::"), sizeof(kMessageTypes) / sizeof(kMessageTypes[0]));
    for (const char* type : kMessageTypes)
    {
        EXPECT_NE(registry.find(std::string("\"") + type + "\""), std::string::npos)
            << "the registry does not describe " << type;
    }

    // The registry of a package describes the types its own inputs declare. The Time of
    // Header's import is declared by astra_builtin_interfaces, so its entry (and its file)
    // belongs to that package's registry: a tool resolves it by merging the two, never by
    // finding one type described twice (docs/design/astra_std_msgs.md section 7).
    EXPECT_EQ(count_of(registry, "\"astra_builtin_interfaces::msg::"), 0U);
    EXPECT_EQ(registry.find("\"astra_builtin_interfaces::msg::Time\""), std::string::npos);
}

TEST(StdMsgsPackage, ThePackageNameIsTheRegistryDirectoryName)
{
    EXPECT_STREQ(astra::std_msgs::package_name(), "astra_std_msgs");
    EXPECT_NE(std::string(ASTRA_STD_MSGS_REGISTRY).find(astra::std_msgs::package_name()), std::string::npos);
}
