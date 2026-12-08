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

#include "diagnostic_msgs/msg/diagnostic_array.hpp"
#include "diagnostic_msgs/msg/diagnostic_status.hpp"
#include "diagnostic_msgs/msg/key_value.hpp"
#include "std_msgs/msg/header.hpp"

// The nested types of DiagnosticArray are the imported std_msgs::msg::Header and the own
// diagnostic_msgs types, not copies.
static_assert(std::is_same<decltype(diagnostic_msgs::msg::DiagnosticArray::header), std_msgs::msg::Header>::value,
              "DiagnosticArray::header must be the imported std_msgs::msg::Header");
static_assert(std::is_same<decltype(diagnostic_msgs::msg::DiagnosticArray::status),
                           std::vector<diagnostic_msgs::msg::DiagnosticStatus>>::value,
              "DiagnosticArray::status must be a sequence of diagnostic_msgs::msg::DiagnosticStatus");
static_assert(std::is_same<decltype(diagnostic_msgs::msg::DiagnosticStatus::values),
                           std::vector<diagnostic_msgs::msg::KeyValue>>::value,
              "DiagnosticStatus::values must be a sequence of diagnostic_msgs::msg::KeyValue");
static_assert(std::is_same<decltype(diagnostic_msgs::msg::DiagnosticStatus::level), std::uint8_t>::value,
              "the ROS 2 octet of DiagnosticStatus::level must stay uint8_t");

// The three messages of diagnostic_msgs.
static const char* const kMessageTypes[] = {"diagnostic_msgs::msg::DiagnosticArray",
                                            "diagnostic_msgs::msg::DiagnosticStatus",
                                            "diagnostic_msgs::msg::KeyValue"};

TEST(DiagnosticMsgsDiagnosticArray, RoundTripsTheNestedStatusAndKeyValues)
{
    diagnostic_msgs::msg::DiagnosticArray written;
    written.header.stamp.sec = 31;
    written.header.stamp.nanosec = 500U;
    written.header.frame_id = "base_link";
    written.status.resize(2);
    written.status[0].level = 0;
    written.status[0].name = "motor";
    written.status[0].message = "ok";
    written.status[0].hardware_id = "board-1";
    written.status[0].values.resize(2);
    written.status[0].values[0].key = "temperature";
    written.status[0].values[0].value = "41.5";
    written.status[0].values[1].key = "voltage";
    written.status[0].values[1].value = "24.1";
    written.status[1].level = 2;
    written.status[1].name = "lidar";
    written.status[1].message = "no response";

    const std::vector<std::uint8_t> bytes =
        serialize(written, diagnostic_msgs::msg::DiagnosticArray_descriptor);
    ASSERT_FALSE(bytes.empty());

    diagnostic_msgs::msg::DiagnosticArray read;
    ASSERT_TRUE(deserialize(bytes, diagnostic_msgs::msg::DiagnosticArray_descriptor, &read));
    EXPECT_EQ(read.header.stamp.sec, written.header.stamp.sec);
    EXPECT_EQ(read.header.stamp.nanosec, written.header.stamp.nanosec);
    EXPECT_EQ(read.header.frame_id, written.header.frame_id);
    ASSERT_EQ(read.status.size(), written.status.size());
    for (std::size_t index = 0; index < read.status.size(); ++index)
    {
        EXPECT_EQ(read.status[index].level, written.status[index].level) << "status[" << index << "]";
        EXPECT_EQ(read.status[index].name, written.status[index].name) << "status[" << index << "]";
        EXPECT_EQ(read.status[index].message, written.status[index].message) << "status[" << index << "]";
        EXPECT_EQ(read.status[index].hardware_id, written.status[index].hardware_id) << "status[" << index << "]";
        ASSERT_EQ(read.status[index].values.size(), written.status[index].values.size());
        for (std::size_t value = 0; value < read.status[index].values.size(); ++value)
        {
            EXPECT_EQ(read.status[index].values[value].key, written.status[index].values[value].key);
            EXPECT_EQ(read.status[index].values[value].value, written.status[index].values[value].value);
        }
    }
}

TEST(DiagnosticMsgsDiagnosticArray, TheDdsDescriptorNamesTheRos2Type)
{
    TypeSupport<diagnostic_msgs::msg::DiagnosticArray> array(diagnostic_msgs::msg::DiagnosticArray_descriptor);
    ASSERT_NE(array.DdsDescriptor(), nullptr);
    EXPECT_EQ(array.DdsDescriptor(), &diagnostic_msgs::msg::diagnostic_msgs_msg_DiagnosticArray_desc);
    EXPECT_STREQ(array.DdsDescriptor()->m_typename, "diagnostic_msgs::msg::DiagnosticArray");
    EXPECT_STREQ(array.TypeName(), "diagnostic_msgs::msg::DiagnosticArray");
}

TEST(DiagnosticMsgsPackage, TheRegistryListsExactlyTheThreeTypesOfThisPackage)
{
    const std::string registry = read_text_file(ASTRA_DIAGNOSTIC_MSGS_REGISTRY);
    ASSERT_FALSE(registry.empty()) << "cannot read " << ASTRA_DIAGNOSTIC_MSGS_REGISTRY;
    EXPECT_EQ(count_of(registry, "\"diagnostic_msgs::msg::"), sizeof(kMessageTypes) / sizeof(kMessageTypes[0]));
    for (const char* type : kMessageTypes)
    {
        EXPECT_NE(registry.find(std::string("\"") + type + "\""), std::string::npos)
            << "the registry does not describe " << type;
    }
    EXPECT_EQ(count_of(registry, "\"std_msgs::msg::"), 0U);
    EXPECT_EQ(count_of(registry, "\"geometry_msgs::msg::"), 0U);
    EXPECT_EQ(count_of(registry, "\"builtin_interfaces::msg::"), 0U);
}
