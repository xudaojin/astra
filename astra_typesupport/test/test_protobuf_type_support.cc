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
#include "astra/typesupport/protobuf_type_support.hpp"
#include "astra/typesupport/type_support.hpp"
#include "vehicle_state.pb.h"

namespace
{

    using astra::msg::v1::VehicleState;
    using astra::msg::v1::WheelSpeed;
    using astra::typesupport::ProtobufTypeSupport;
    using astra::typesupport::TypeSupportPtr;

    constexpr const char kTypeName[] = "astra.msg.v1.VehicleState";
    constexpr const char kSchemaHash[] = "92ef11c1b9d65819860bd1e3d64d4bc1";

    std::string error_message()
    {
        const astra_rcutils_error_state_t* state = astra_rcutils_get_error_state();
        return (state->message == nullptr) ? std::string() : std::string(state->message);
    }

    class ProtobufTypeSupportTest : public ::testing::Test
    {
    protected:
        void SetUp() override { astra_rcutils_reset_error_state(); }

        ProtobufTypeSupport<VehicleState> support_{kTypeName, kSchemaHash};
    };

} // namespace

TEST_F(ProtobufTypeSupportTest, ReportsTheIdentityGivenToTheConstructor)
{
    EXPECT_STREQ(kTypeName, support_.type_name());
    EXPECT_STREQ(kSchemaHash, support_.schema_hash());
    EXPECT_TRUE(astra::typesupport::is_valid_schema_hash(support_.schema_hash()));
}

TEST_F(ProtobufTypeSupportTest, SerializeReplacesBufferContents)
{
    VehicleState message;
    message.set_vehicle_id("x");
    std::vector<std::uint8_t> buffer(100, 0x7F);

    ASSERT_TRUE(support_.serialize(&message, buffer));
    EXPECT_EQ(message.ByteSizeLong(), buffer.size());
    ASSERT_FALSE(buffer.empty());
    EXPECT_EQ(0x0A, buffer[0]); // field 1, wire type 2: the encoded vehicle_id
}

TEST_F(ProtobufTypeSupportTest, EmptyMessageRoundTrip)
{
    VehicleState empty;
    std::vector<std::uint8_t> buffer{0xAA, 0xBB};

    ASSERT_TRUE(support_.serialize(&empty, buffer));
    EXPECT_TRUE(buffer.empty());

    VehicleState parsed;
    parsed.set_vehicle_id("stale");
    ASSERT_TRUE(support_.deserialize(buffer.data(), buffer.size(), &parsed));
    EXPECT_TRUE(parsed.vehicle_id().empty());
    EXPECT_EQ(empty.SerializeAsString(), parsed.SerializeAsString());
}

TEST_F(ProtobufTypeSupportTest, LargeRepeatedFieldRoundTrip)
{
    VehicleState message;
    message.set_vehicle_id("vehicle-42");
    message.set_speed_mps(12.5);
    message.set_stamp_ns(1234567890123LL);
    for (int i = 0; i < 20000; ++i)
    {
        message.add_wheel_speeds(static_cast<double>(i) * 0.25);
    }

    std::vector<std::uint8_t> buffer;
    ASSERT_TRUE(support_.serialize(&message, buffer));
    EXPECT_EQ(message.ByteSizeLong(), buffer.size());
    EXPECT_GT(buffer.size(), 160000U);

    VehicleState parsed;
    ASSERT_TRUE(support_.deserialize(buffer.data(), buffer.size(), &parsed));
    ASSERT_EQ(message.wheel_speeds_size(), parsed.wheel_speeds_size());
    for (int i = 0; i < message.wheel_speeds_size(); ++i)
    {
        EXPECT_DOUBLE_EQ(message.wheel_speeds(i), parsed.wheel_speeds(i));
    }
    EXPECT_EQ("vehicle-42", parsed.vehicle_id());
    EXPECT_DOUBLE_EQ(12.5, parsed.speed_mps());
    EXPECT_EQ(1234567890123LL, parsed.stamp_ns());
}

TEST_F(ProtobufTypeSupportTest, BinaryBytesRoundTrip)
{
    std::string payload;
    payload.reserve(256U * 32U);
    for (int repeat = 0; repeat < 32; ++repeat)
    {
        for (int byte = 0; byte < 256; ++byte)
        {
            payload.push_back(static_cast<char>(byte));
        }
    }

    VehicleState message;
    message.set_payload(payload);
    std::vector<std::uint8_t> buffer;
    ASSERT_TRUE(support_.serialize(&message, buffer));

    VehicleState parsed;
    ASSERT_TRUE(support_.deserialize(buffer.data(), buffer.size(), &parsed));
    EXPECT_EQ(8192U, parsed.payload().size());
    EXPECT_EQ(payload, parsed.payload());
}

TEST_F(ProtobufTypeSupportTest, SerializeRejectsNullMessage)
{
    std::vector<std::uint8_t> buffer{1, 2, 3};
    EXPECT_FALSE(support_.serialize(nullptr, buffer));
    EXPECT_TRUE(buffer.empty()); // failure always leaves the buffer empty
    EXPECT_NE(std::string::npos, error_message().find("serialize"));
}

TEST_F(ProtobufTypeSupportTest, DeserializeRejectsNullMessage)
{
    const std::vector<std::uint8_t> bytes{0x0A, 0x01, 'a'};
    EXPECT_FALSE(support_.deserialize(bytes.data(), bytes.size(), nullptr));
    EXPECT_NE(std::string::npos, error_message().find("deserialize"));
}

TEST_F(ProtobufTypeSupportTest, DeserializeRejectsNullDataWithNonZeroSize)
{
    VehicleState message;
    EXPECT_FALSE(support_.deserialize(nullptr, 4, &message));
    EXPECT_FALSE(error_message().empty());
}

TEST_F(ProtobufTypeSupportTest, DeserializeAcceptsZeroBytesAsAnEmptyMessage)
{
    VehicleState message;
    EXPECT_TRUE(support_.deserialize(nullptr, 0, &message));
    EXPECT_EQ(0U, message.ByteSizeLong());
    EXPECT_TRUE(error_message().empty());
}

TEST_F(ProtobufTypeSupportTest, DeserializeRejectsGarbageWithoutCrashing)
{
    const std::vector<std::vector<std::uint8_t>> garbage = {
        {0xFF},
        {0xFF, 0xFF, 0xFF, 0xFF},
        {0x12, 0x7F},
        {0x0A, 0x05, 'a', 'b'},
        std::vector<std::uint8_t>(64, 0xC0),
        std::vector<std::uint8_t>(1, 0x0B),
    };

    for (const auto& bytes : garbage)
    {
        VehicleState message;
        astra_rcutils_reset_error_state();
        EXPECT_FALSE(support_.deserialize(bytes.data(), bytes.size(), &message))
            << "garbage of " << bytes.size() << " bytes was accepted";
        EXPECT_FALSE(error_message().empty()) << "no error state for " << bytes.size() << " bytes";
    }
}

TEST_F(ProtobufTypeSupportTest, DeserializeRejectsTrailingGarbage)
{
    VehicleState message;
    message.set_vehicle_id("valid");
    std::string bytes = message.SerializeAsString();
    bytes.push_back(static_cast<char>(0xFF));

    VehicleState parsed;
    EXPECT_FALSE(support_.deserialize(reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size(), &parsed));
}

// Parsing a payload cannot prove which message type produced it: a structurally
// valid wire encoding whose fields do not match this message is parsed and its
// fields become unknown fields. That is exactly why the wire protocol carries
// schema_hash and why the runtime rejects a sample through
// TypeSupport::matches()/the registry instead of relying on parse errors
// (docs/02-wire-protocol.md §3).
TEST_F(ProtobufTypeSupportTest, AcceptsAForeignPayloadWhichIsWhySchemaHashExists)
{
    WheelSpeed other;
    other.set_value(1.5);
    const std::string bytes = other.SerializeAsString();

    VehicleState message;
    ASSERT_TRUE(support_.deserialize(reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size(), &message));
    // Nothing of the foreign payload landed in the known fields.
    EXPECT_TRUE(message.vehicle_id().empty());
    EXPECT_DOUBLE_EQ(0.0, message.speed_mps());
    EXPECT_EQ(0, message.wheel_speeds_size());
}

TEST_F(ProtobufTypeSupportTest, IsStillUsableAfterAFailedDeserialize)
{
    VehicleState garbage;
    ASSERT_FALSE(
        support_.deserialize(reinterpret_cast<const std::uint8_t*>("-"), static_cast<std::size_t>(1), &garbage));

    VehicleState message;
    message.set_vehicle_id("after-failure");
    std::vector<std::uint8_t> buffer;
    ASSERT_TRUE(support_.serialize(&message, buffer));

    VehicleState parsed;
    ASSERT_TRUE(support_.deserialize(buffer.data(), buffer.size(), &parsed));
    EXPECT_EQ("after-failure", parsed.vehicle_id());
}

TEST_F(ProtobufTypeSupportTest, WorksThroughAConstBasePointer)
{
    TypeSupportPtr support = std::make_shared<ProtobufTypeSupport<VehicleState>>(kTypeName, kSchemaHash);
    ASSERT_NE(nullptr, support);

    VehicleState message;
    message.set_vehicle_id("through-base");
    message.add_wheel_speeds(2.5);
    std::vector<std::uint8_t> buffer;
    ASSERT_TRUE(support->serialize(&message, buffer));

    std::unique_ptr<void, astra::typesupport::MessageDeleter> created = support->create_message();
    ASSERT_NE(nullptr, created.get());
    ASSERT_TRUE(support->deserialize(buffer, created.get()));

    std::vector<std::uint8_t> reserialized;
    ASSERT_TRUE(support->serialize(created.get(), reserialized));
    EXPECT_EQ(buffer, reserialized);
}
