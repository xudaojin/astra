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

#include "astra/rcutils/error_handling.hpp"
#include "astra/typesupport/idl_type_support_bridge.hpp"
#include "astra/typesupport/type_support.hpp"

#include "astra/msg/v1/vehicle_state.hpp"

// The TypeSupportPtr adapter of an IDL generated type
// (docs/design/astra_typesupport.md §9.10): every entity of astra_rcl and astra_rclcpp
// holds one of these, and its identity checks run before a single byte is converted,
// so the adapter is the one place a table that does not describe its type must be
// refused. The types come from test/idl/vehicle_state.idl.

namespace
{

    using astra::msg::v1::VehicleState;
    using astra::typesupport::IdlTypeSupportOps;
    using astra::typesupport::TypeSupportPtr;

    // The IDL fully qualified name, i.e. the DDS type_name of the type (the retired protobuf
    // message used dots, the IDL module separator is "::").
    constexpr const char kTypeName[] = "astra::msg::v1::VehicleState";

    std::string error_message()
    {
        const astra_rcutils_error_state_t* state = astra_rcutils_get_error_state();
        return (state->message == nullptr) ? std::string() : std::string(state->message);
    }

    const IdlTypeSupportOps& vehicle_state_ops()
    {
        return *astra_idl_type_support_ops(static_cast<const VehicleState*>(nullptr));
    }

    class IdlTypeSupportBridgeTest : public ::testing::Test
    {
    protected:
        void SetUp() override { astra_rcutils_reset_error_state(); }

        TypeSupportPtr support_ = astra::typesupport::make_idl_type_support(vehicle_state_ops());
    };

} // namespace

TEST_F(IdlTypeSupportBridgeTest, ExposesTheGeneratedIdentity)
{
    ASSERT_NE(nullptr, support_);
    EXPECT_STREQ(kTypeName, support_->type_name());
    EXPECT_TRUE(astra::typesupport::is_valid_schema_hash(support_->schema_hash()));
    // The table is the only source of both strings, so the adapter must not rewrite them.
    EXPECT_STREQ(vehicle_state_ops().type_name(), support_->type_name());
    EXPECT_STREQ(vehicle_state_ops().schema_hash(), support_->schema_hash());
}

TEST_F(IdlTypeSupportBridgeTest, SerializeReplacesBufferContents)
{
    ASSERT_NE(nullptr, support_);
    VehicleState message;
    message.vehicle_id = "x";
    std::vector<std::uint8_t> buffer(100, 0x7F);

    ASSERT_TRUE(support_->serialize(&message, buffer)) << error_message();
    ASSERT_FALSE(buffer.empty());
    // The 100 stale bytes are gone: the adapter clears the buffer before the codec
    // writes into it, so nothing of a previous sample survives.
    EXPECT_LT(buffer.size(), 100U);
    std::vector<std::uint8_t> expected;
    ASSERT_TRUE(support_->serialize(&message, expected));
    EXPECT_EQ(expected, buffer);
}

TEST_F(IdlTypeSupportBridgeTest, DefaultMessageRoundTrip)
{
    ASSERT_NE(nullptr, support_);
    VehicleState empty;
    std::vector<std::uint8_t> buffer{0xAA, 0xBB};

    ASSERT_TRUE(support_->serialize(&empty, buffer)) << error_message();

    VehicleState parsed;
    parsed.vehicle_id = "stale";
    parsed.stamp_ns = 99;
    parsed.wheel_speeds = {1.0};
    ASSERT_TRUE(support_->deserialize(buffer.data(), buffer.size(), &parsed)) << error_message();
    EXPECT_TRUE(parsed.vehicle_id.empty());
    EXPECT_EQ(0, parsed.stamp_ns);
    EXPECT_TRUE(parsed.wheel_speeds.empty());
    EXPECT_TRUE(parsed.payload.empty());
}

TEST_F(IdlTypeSupportBridgeTest, LargeRepeatedFieldRoundTrip)
{
    ASSERT_NE(nullptr, support_);
    VehicleState message;
    message.vehicle_id = "vehicle-42";
    message.speed_mps = 12.5;
    message.stamp_ns = 1234567890123LL;
    for (int i = 0; i < 20000; ++i)
    {
        message.wheel_speeds.push_back(static_cast<double>(i) * 0.25);
    }

    std::vector<std::uint8_t> buffer;
    ASSERT_TRUE(support_->serialize(&message, buffer)) << error_message();
    EXPECT_GT(buffer.size(), 160000U);

    VehicleState parsed;
    ASSERT_TRUE(support_->deserialize(buffer.data(), buffer.size(), &parsed)) << error_message();
    ASSERT_EQ(message.wheel_speeds.size(), parsed.wheel_speeds.size());
    for (std::size_t i = 0; i < message.wheel_speeds.size(); ++i)
    {
        ASSERT_DOUBLE_EQ(message.wheel_speeds[i], parsed.wheel_speeds[i]);
    }
    EXPECT_EQ("vehicle-42", parsed.vehicle_id);
    EXPECT_DOUBLE_EQ(12.5, parsed.speed_mps);
    EXPECT_EQ(1234567890123LL, parsed.stamp_ns);
}

TEST_F(IdlTypeSupportBridgeTest, BinaryPayloadRoundTrip)
{
    ASSERT_NE(nullptr, support_);
    VehicleState message;
    message.payload.reserve(256U * 32U);
    for (int repeat = 0; repeat < 32; ++repeat)
    {
        for (int byte = 0; byte < 256; ++byte)
        {
            message.payload.push_back(static_cast<std::uint8_t>(byte));
        }
    }

    std::vector<std::uint8_t> buffer;
    ASSERT_TRUE(support_->serialize(&message, buffer)) << error_message();

    VehicleState parsed;
    ASSERT_TRUE(support_->deserialize(buffer.data(), buffer.size(), &parsed)) << error_message();
    EXPECT_EQ(8192U, parsed.payload.size());
    EXPECT_EQ(message.payload, parsed.payload);
}

TEST_F(IdlTypeSupportBridgeTest, SerializeRejectsNullMessage)
{
    ASSERT_NE(nullptr, support_);
    std::vector<std::uint8_t> buffer{1, 2, 3};
    EXPECT_FALSE(support_->serialize(nullptr, buffer));
    EXPECT_TRUE(buffer.empty()); // failure always leaves the buffer empty
    EXPECT_NE(std::string::npos, error_message().find("serialize")) << error_message();
}

TEST_F(IdlTypeSupportBridgeTest, DeserializeRejectsNullMessage)
{
    ASSERT_NE(nullptr, support_);
    const std::vector<std::uint8_t> bytes{0x01, 0x00, 0x00, 0x00};
    EXPECT_FALSE(support_->deserialize(bytes.data(), bytes.size(), nullptr));
    EXPECT_FALSE(error_message().empty());
}

TEST_F(IdlTypeSupportBridgeTest, DeserializeRejectsNullDataWithNonZeroSize)
{
    ASSERT_NE(nullptr, support_);
    VehicleState message;
    EXPECT_FALSE(support_->deserialize(nullptr, 4, &message));
    EXPECT_NE(std::string::npos, error_message().find("data is null")) << error_message();
}

TEST_F(IdlTypeSupportBridgeTest, DeserializeRejectsGarbageWithoutCrashing)
{
    ASSERT_NE(nullptr, support_);
    // Every entry is structurally impossible for an @appendable struct whose first
    // member is a string: a length that cannot fit the sample, or a sample that ends
    // inside a value.
    const std::vector<std::vector<std::uint8_t>> garbage = {
        {0xFF},
        {0xFF, 0xFF, 0xFF, 0xFF},
        {0x12, 0x7F},
        {0x0A, 0x05, 'a', 'b'},
        {0x00, 0x00, 0x00, 0x00}, // string length 0, then the sample ends inside the double
        std::vector<std::uint8_t>(64, 0xC0),
        std::vector<std::uint8_t>(1, 0x0B),
    };

    // Only the two argument checks of the codec set the rcutils error state; a sample
    // that simply does not decode returns false on its own, which is why the assertion
    // here is the rejection and not the diagnostic.
    for (const auto& bytes : garbage)
    {
        VehicleState message;
        astra_rcutils_reset_error_state();
        EXPECT_FALSE(support_->deserialize(bytes.data(), bytes.size(), &message))
            << "garbage of " << bytes.size() << " bytes was accepted";
        EXPECT_TRUE(message.vehicle_id.empty()) << "a rejected sample left data behind";
    }
}

TEST_F(IdlTypeSupportBridgeTest, IsStillUsableAfterAFailedDeserialize)
{
    ASSERT_NE(nullptr, support_);
    VehicleState garbage;
    const std::vector<std::uint8_t> one_byte{0xFF};
    ASSERT_FALSE(support_->deserialize(one_byte.data(), one_byte.size(), &garbage));

    VehicleState message;
    message.vehicle_id = "after-failure";
    std::vector<std::uint8_t> buffer;
    ASSERT_TRUE(support_->serialize(&message, buffer)) << error_message();

    VehicleState parsed;
    ASSERT_TRUE(support_->deserialize(buffer.data(), buffer.size(), &parsed)) << error_message();
    EXPECT_EQ("after-failure", parsed.vehicle_id);
}

TEST_F(IdlTypeSupportBridgeTest, WorksThroughAConstBasePointer)
{
    ASSERT_NE(nullptr, support_);
    VehicleState message;
    message.vehicle_id = "through-base";
    message.wheel_speeds.push_back(2.5);
    std::vector<std::uint8_t> buffer;
    ASSERT_TRUE(support_->serialize(&message, buffer)) << error_message();

    std::unique_ptr<void, astra::typesupport::MessageDeleter> created = support_->create_message();
    ASSERT_NE(nullptr, created.get());
    ASSERT_TRUE(support_->deserialize(buffer, created.get())) << error_message();

    std::vector<std::uint8_t> reserialized;
    ASSERT_TRUE(support_->serialize(created.get(), reserialized)) << error_message();
    EXPECT_EQ(buffer, reserialized);
}

// A generated table always satisfies both checks; a hand written one has to say the
// same thing, because the schema hash is the only type-mismatch defence of the wire
// protocol (docs/02-wire-protocol.md §5).
TEST_F(IdlTypeSupportBridgeTest, RefusesATableWithANullFunctionPointer)
{
    astra_rcutils_reset_error_state();
    IdlTypeSupportOps incomplete = vehicle_state_ops();
    incomplete.destroy_message = nullptr;
    EXPECT_EQ(nullptr, astra::typesupport::make_idl_type_support(incomplete));
    EXPECT_NE(std::string::npos, error_message().find("null function pointer")) << error_message();
}

TEST_F(IdlTypeSupportBridgeTest, RefusesATableWithAnInvalidSchemaHash)
{
    astra_rcutils_reset_error_state();
    IdlTypeSupportOps bad_hash = vehicle_state_ops();
    bad_hash.schema_hash = []() -> const char* { return "not-a-schema-hash"; };
    EXPECT_EQ(nullptr, astra::typesupport::make_idl_type_support(bad_hash));
    EXPECT_NE(std::string::npos, error_message().find("schema hash")) << error_message();
}
