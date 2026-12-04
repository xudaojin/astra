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
 * @date    2026-11-05
 *****************************************************************************/
#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "astra/typesupport/type_registry.hpp"
#include "header.astra.hpp"
#include "no_package.astra.hpp"
#include "vehicle_state.astra.hpp"

namespace
{

    bool is_lowercase_hex_32(const std::string& hash)
    {
        if (hash.size() != 32U)
        {
            return false;
        }
        for (const char character : hash)
        {
            if (!((character >= '0' && character <= '9') || (character >= 'a' && character <= 'f')))
            {
                return false;
            }
        }
        return true;
    }

} // namespace

TEST(GeneratedTypes, RegistersItselfDuringStaticInitialization)
{
    const astra::typesupport::TypeSupportPtr generated = astra_generated::astra_test_idl_v1_VehicleState_type_support();
    ASSERT_TRUE(generated != nullptr);

    astra::typesupport::TypeRegistry& registry = astra::typesupport::TypeRegistry::instance();
    const astra::typesupport::TypeSupportPtr registered = registry.find("astra.test.idl.v1.VehicleState");
    ASSERT_TRUE(registered != nullptr) << "the generated static initializer did not register";
    EXPECT_EQ(registered.get(), generated.get());
    EXPECT_TRUE(registry.has("astra.test.idl.v1.Header"));
    EXPECT_TRUE(registry.has("astra.test.idl.v1.VehicleState.Wheel"));
}

TEST(GeneratedTypes, TypeNameAndSchemaHashFollowTheContract)
{
    const astra::typesupport::TypeSupportPtr type = astra_generated::astra_test_idl_v1_VehicleState_type_support();
    ASSERT_TRUE(type != nullptr);
    EXPECT_STREQ(astra_generated::astra_test_idl_v1_VehicleState_type_name, "astra.test.idl.v1.VehicleState");
    EXPECT_STREQ(type->type_name(), "astra.test.idl.v1.VehicleState");
    EXPECT_EQ(std::string(astra_generated::astra_test_idl_v1_VehicleState_schema_hash),
              std::string(type->schema_hash()));
    EXPECT_TRUE(is_lowercase_hex_32(type->schema_hash())) << type->schema_hash();
    EXPECT_TRUE(astra::typesupport::is_valid_schema_hash(type->schema_hash()));

    // A nested message has its own identity and the hash of its file.
    const astra::typesupport::TypeSupportPtr wheel =
        astra_generated::astra_test_idl_v1_VehicleState_Wheel_type_support();
    ASSERT_TRUE(wheel != nullptr);
    EXPECT_STREQ(wheel->type_name(), "astra.test.idl.v1.VehicleState.Wheel");
    EXPECT_EQ(std::string(wheel->schema_hash()), std::string(type->schema_hash()));
}

TEST(GeneratedTypes, AdlHookFindsTheSameInstance)
{
    // Unqualified call: only argument dependent lookup can reach the hook that the
    // generated header declares inside the message's package namespace (the test
    // body lives in the global namespace).
    astra::test::idl::v1::VehicleState* state = nullptr;
    const astra::typesupport::TypeSupportPtr through_adl = astra_msg_type_support(state);
    ASSERT_TRUE(through_adl != nullptr);
    EXPECT_EQ(through_adl.get(), astra_generated::astra_test_idl_v1_VehicleState_type_support().get());

    astra::test::idl::v1::Header* header = nullptr;
    EXPECT_EQ(astra_msg_type_support(header).get(), astra_generated::astra_test_idl_v1_Header_type_support().get());

    // Nested messages get their hook in the package namespace too.
    astra::test::idl::v1::VehicleState::Wheel* wheel = nullptr;
    EXPECT_EQ(astra_msg_type_support(wheel).get(),
              astra_generated::astra_test_idl_v1_VehicleState_Wheel_type_support().get());

    // A .proto without a package puts the hook in the global namespace.
    ::BareCommand* bare = nullptr;
    EXPECT_EQ(astra_msg_type_support(bare).get(), astra_generated::BareCommand_type_support().get());
}

TEST(GeneratedTypes, ProtobufRoundTripThroughTheTypeErasedInterface)
{
    astra::test::idl::v1::VehicleState message;
    message.mutable_header()->set_frame_id("map");
    message.mutable_header()->set_stamp_ns(123456789);
    message.set_speed_mps(3.5);
    message.set_gear(astra::test::idl::v1::VehicleState::GEAR_DRIVE);
    message.add_wheels()->set_speed_mps(1.25);

    const astra::typesupport::TypeSupportPtr type = astra_generated::astra_test_idl_v1_VehicleState_type_support();
    ASSERT_TRUE(type != nullptr);

    std::vector<std::uint8_t> buffer;
    ASSERT_TRUE(type->serialize(&message, buffer));
    ASSERT_FALSE(buffer.empty());

    astra::test::idl::v1::VehicleState parsed;
    ASSERT_TRUE(type->deserialize(buffer.data(), buffer.size(), &parsed));
    EXPECT_EQ(parsed.header().frame_id(), "map");
    EXPECT_EQ(parsed.header().stamp_ns(), 123456789);
    EXPECT_DOUBLE_EQ(parsed.speed_mps(), 3.5);
    EXPECT_EQ(parsed.gear(), astra::test::idl::v1::VehicleState::GEAR_DRIVE);
    ASSERT_EQ(parsed.wheels_size(), 1);
    EXPECT_DOUBLE_EQ(parsed.wheels(0).speed_mps(), 1.25);
}

TEST(GeneratedTypes, CreateMessageReturnsAUsableInstance)
{
    const astra::typesupport::TypeSupportPtr type = astra_generated::astra_test_idl_v1_VehicleState_type_support();
    ASSERT_TRUE(type != nullptr);

    std::unique_ptr<void, astra::typesupport::MessageDeleter> owned = type->create_message();
    ASSERT_TRUE(owned != nullptr);
    auto* message = static_cast<astra::test::idl::v1::VehicleState*>(owned.get());
    message->mutable_header()->set_frame_id("odom");
    message->set_speed_mps(7.0);

    std::vector<std::uint8_t> buffer;
    ASSERT_TRUE(type->serialize(owned.get(), buffer));
    std::unique_ptr<void, astra::typesupport::MessageDeleter> parsed_owner = type->create_message();
    ASSERT_TRUE(parsed_owner != nullptr);
    auto* parsed = static_cast<astra::test::idl::v1::VehicleState*>(parsed_owner.get());
    ASSERT_TRUE(type->deserialize(buffer.data(), buffer.size(), parsed));
    EXPECT_EQ(parsed->header().frame_id(), "odom");
    EXPECT_DOUBLE_EQ(parsed->speed_mps(), 7.0);
}

TEST(GeneratedTypes, RejectsCorruptedBytes)
{
    const astra::typesupport::TypeSupportPtr type = astra_generated::astra_test_idl_v1_VehicleState_type_support();
    ASSERT_TRUE(type != nullptr);
    const std::uint8_t garbage[] = {0xffU, 0xffU, 0xffU, 0xffU};
    astra::test::idl::v1::VehicleState parsed;
    EXPECT_FALSE(type->deserialize(garbage, sizeof(garbage), &parsed));
}

TEST(GeneratedTypes, RoundTripsAnEmptyMessage)
{
    const astra::typesupport::TypeSupportPtr type = astra_generated::astra_test_idl_v1_VehicleState_type_support();
    ASSERT_TRUE(type != nullptr);
    astra::test::idl::v1::VehicleState empty;
    std::vector<std::uint8_t> buffer;
    ASSERT_TRUE(type->serialize(&empty, buffer));
    EXPECT_TRUE(buffer.empty());
    astra::test::idl::v1::VehicleState parsed;
    EXPECT_TRUE(type->deserialize(buffer.data(), buffer.size(), &parsed));
    EXPECT_FALSE(parsed.has_header());
}
