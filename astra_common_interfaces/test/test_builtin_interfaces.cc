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

#include "builtin_interfaces_msg_Duration.hpp"
#include "builtin_interfaces_msg_Time.hpp"

// The two types of builtin_interfaces, as the package installs them: the round trip, the
// DDS type name idlc produced and the registry the install ships
// (docs/design/astra_common_interfaces.md section 7).

TEST(BuiltinInterfacesTime, RoundTripsSecondsAndNanoseconds)
{
    builtin_interfaces::msg::Time written;
    written.sec = -2;
    written.nanosec = 300000000U;

    const std::vector<std::uint8_t> bytes = serialize(written, builtin_interfaces::msg::Time_descriptor);
    ASSERT_FALSE(bytes.empty());

    builtin_interfaces::msg::Time read;
    ASSERT_TRUE(deserialize(bytes, builtin_interfaces::msg::Time_descriptor, &read));
    EXPECT_EQ(read.sec, written.sec);
    EXPECT_EQ(read.nanosec, written.nanosec);
}

TEST(BuiltinInterfacesDuration, RoundTripsSecondsAndNanoseconds)
{
    builtin_interfaces::msg::Duration written;
    written.sec = 7;
    written.nanosec = 700000000U;

    const std::vector<std::uint8_t> bytes = serialize(written, builtin_interfaces::msg::Duration_descriptor);
    builtin_interfaces::msg::Duration read;
    ASSERT_TRUE(deserialize(bytes, builtin_interfaces::msg::Duration_descriptor, &read));
    EXPECT_EQ(read.sec, written.sec);
    EXPECT_EQ(read.nanosec, written.nanosec);
}

TEST(BuiltinInterfacesTime, TheDdsDescriptorNamesTheRos2Type)
{
    TypeSupport<builtin_interfaces::msg::Time> time(builtin_interfaces::msg::Time_descriptor);
    ASSERT_NE(time.DdsDescriptor(), nullptr);
    EXPECT_EQ(time.DdsDescriptor(), &builtin_interfaces::msg::builtin_interfaces_msg_Time_desc);
    EXPECT_STREQ(time.DdsDescriptor()->m_typename, "builtin_interfaces::msg::Time");
    EXPECT_STREQ(time.TypeName(), "builtin_interfaces::msg::Time");
}

TEST(BuiltinInterfacesPackage, TheRegistryListsExactlyTheTwoTypesOfThisPackage)
{
    const std::string registry = read_text_file(ASTRA_BUILTIN_INTERFACES_REGISTRY);
    ASSERT_FALSE(registry.empty()) << "cannot read " << ASTRA_BUILTIN_INTERFACES_REGISTRY;
    EXPECT_NE(registry.find("\"schema_version\""), std::string::npos);
    EXPECT_EQ(count_of(registry, "\"builtin_interfaces::msg::"), 2U);
    EXPECT_NE(registry.find("\"builtin_interfaces::msg::Time\""), std::string::npos);
    EXPECT_NE(registry.find("\"builtin_interfaces::msg::Duration\""), std::string::npos);
}
