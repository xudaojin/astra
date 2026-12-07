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
#include <vector>

#include <dds/ddsc/dds_public_impl.h>

#include "astra/builtin_interfaces/package.hpp"
#include "astra/typesupport/idl_type_support.hpp"
#include "astra_builtin_interfaces_msg_Duration.hpp"
#include "astra_builtin_interfaces_msg_Time.hpp"

// The package as it is installed: the round trip of both types, the DDS type name idlc
// produced for them, and the type registry the install ships
// (docs/design/astra_builtin_interfaces.md section 6).

namespace
{

    using astra::typesupport::TypeDescriptor;
    using astra::typesupport::TypeSupport;

    constexpr const char kTimeTypeName[] = "astra_builtin_interfaces::msg::Time";
    constexpr const char kDurationTypeName[] = "astra_builtin_interfaces::msg::Duration";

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

TEST(BuiltinInterfacesTime, RoundTripsTheSignedSecondsAndNanoseconds)
{
    astra_builtin_interfaces::msg::Time written;
    written.sec = -2;
    written.nanosec = 300000000U;

    const std::vector<std::uint8_t> bytes =
        serialize(written, astra_builtin_interfaces::msg::Time_descriptor);
    ASSERT_FALSE(bytes.empty());

    astra_builtin_interfaces::msg::Time read;
    ASSERT_TRUE(deserialize(bytes, astra_builtin_interfaces::msg::Time_descriptor, &read));
    EXPECT_EQ(read.sec, written.sec);
    EXPECT_EQ(read.nanosec, written.nanosec);
}

TEST(BuiltinInterfacesDuration, RoundTripsTheSignedSecondsAndNanoseconds)
{
    astra_builtin_interfaces::msg::Duration written;
    written.sec = 1;
    written.nanosec = 700000000U;

    const std::vector<std::uint8_t> bytes =
        serialize(written, astra_builtin_interfaces::msg::Duration_descriptor);
    ASSERT_FALSE(bytes.empty());

    astra_builtin_interfaces::msg::Duration read;
    ASSERT_TRUE(deserialize(bytes, astra_builtin_interfaces::msg::Duration_descriptor, &read));
    EXPECT_EQ(read.sec, written.sec);
    EXPECT_EQ(read.nanosec, written.nanosec);
}

TEST(BuiltinInterfacesTime, TheDdsDescriptorNamesTheIdlType)
{
    TypeSupport<astra_builtin_interfaces::msg::Time> time(astra_builtin_interfaces::msg::Time_descriptor);
    ASSERT_NE(time.DdsDescriptor(), nullptr);
    // The C symbol is what the DDS backends register, so a match pins the flattened name
    // the generator computed to the one idlc actually emitted.
    // The generated header declares the C symbol inside the IDL namespace (it carries
    // C linkage, so the symbol itself is the global one idlc emitted).
    EXPECT_EQ(time.DdsDescriptor(), &astra_builtin_interfaces::msg::astra_builtin_interfaces_msg_Time_desc);
    EXPECT_STREQ(time.DdsDescriptor()->m_typename, kTimeTypeName);
    EXPECT_STREQ(time.TypeName(), kTimeTypeName);

    TypeSupport<astra_builtin_interfaces::msg::Duration> duration(
        astra_builtin_interfaces::msg::Duration_descriptor);
    ASSERT_NE(duration.DdsDescriptor(), nullptr);
    EXPECT_EQ(duration.DdsDescriptor(), &astra_builtin_interfaces::msg::astra_builtin_interfaces_msg_Duration_desc);
    EXPECT_STREQ(duration.DdsDescriptor()->m_typename, kDurationTypeName);
}

TEST(BuiltinInterfacesPackage, TheRegistryListsBothTypes)
{
    const std::string registry = read_text_file(ASTRA_BUILTIN_INTERFACES_REGISTRY);
    ASSERT_FALSE(registry.empty()) << "cannot read " << ASTRA_BUILTIN_INTERFACES_REGISTRY;
    EXPECT_NE(registry.find("\"schema_version\""), std::string::npos);

    EXPECT_EQ(count_of(registry, "\"astra_builtin_interfaces::msg::"), 2U);
    EXPECT_NE(registry.find("\"astra_builtin_interfaces::msg::Time\""), std::string::npos);
    EXPECT_NE(registry.find("\"astra_builtin_interfaces::msg::Duration\""), std::string::npos);
}

TEST(BuiltinInterfacesPackage, ThePackageNameIsTheRegistryDirectoryName)
{
    EXPECT_STREQ(astra::builtin_interfaces::package_name(), "astra_builtin_interfaces");
    EXPECT_NE(std::string(ASTRA_BUILTIN_INTERFACES_REGISTRY).find(astra::builtin_interfaces::package_name()),
              std::string::npos);
}
