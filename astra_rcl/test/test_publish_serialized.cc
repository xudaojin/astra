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
 * @date    2026-12-08
 *****************************************************************************/
#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "astra/rcl/context.hpp"
#include "astra/rcl/errors.hpp"
#include "astra/rcl/node.hpp"
#include "astra/rcl/publisher.hpp"
#include "astra/rcl/sample.hpp"
#include "astra/rcl/subscription.hpp"
#include "astra/rcl/type_support.hpp"

#include "idl_type_support.hpp"
#include "rcl_test_support.hpp"

namespace
{

    using astra_rcl_test::GearReport;
    using astra_rcl_test::kFakeBackendName;
    using astra_rcl_test::kFakeBackendPath;
    using astra_rcl_test::kOtherSchemaHash;
    using astra_rcl_test::kVehicleStateSchemaHash;
    using astra_rcl_test::kVehicleStateTypeName;
    using astra_rcl_test::LastError;
    using astra_rcl_test::OptionsFor;

    constexpr std::uint32_t kTestDomain = 97;
    constexpr char kTopic[] = "/rcl/publish_serialized";

    /// The bytes the tests move: not a valid XCDR1 sample, on purpose. astra_rcl never
    /// looks inside a payload, and the publisher must not either.
    std::vector<std::uint8_t> Payload()
    {
        std::vector<std::uint8_t> bytes;
        for (std::uint8_t value = 0; value < 64; ++value)
        {
            bytes.push_back(value);
        }
        // A 0xff run and a NUL: nothing a "copy up to the terminator" would survive.
        bytes.push_back(0xffU);
        bytes.push_back(0x00U);
        bytes.push_back(0xffU);
        return bytes;
    }

    class PublishSerializedTest : public ::testing::Test
    {
    protected:
        void SetUp() override
        {
            type_support_ = astra_rcl_test::Make<GearReport>(kVehicleStateTypeName, kVehicleStateSchemaHash);
            foreign_ = astra_rcl_test::Make<GearReport>(kVehicleStateTypeName, kOtherSchemaHash);
            const astra_rcl_init_options_t options = OptionsFor(kFakeBackendName, kFakeBackendPath, kTestDomain);
            ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_init_context(&context_, &options)) << LastError();
            ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_node_init(&node_, "serialized", "/rcl", &context_)) << LastError();
        }

        void TearDown() override
        {
            static_cast<void>(astra_rcl_subscription_fini(&subscription_));
            static_cast<void>(astra_rcl_publisher_fini(&publisher_));
            static_cast<void>(astra_rcl_node_fini(&node_));
            static_cast<void>(astra_rcl_shutdown_context(&context_));
        }

        /// Take one sample; returns false when the queue handed nothing over.
        bool Take(astra_rcl_sample_t* sample)
        {
            bool taken = false;
            const astra_rcl_ret_t status = astra_rcl_take_serialized(&subscription_, sample, &taken);
            EXPECT_EQ(ASTRA_RCL_RET_OK, status) << LastError();
            return taken;
        }

        astra_rcl_context_t context_{};
        astra_rcl_node_t node_{};
        astra_rcl_publisher_t publisher_{};
        astra_rcl_subscription_t subscription_{};
        astra_rcl_message_type_support_t type_support_{};
        astra_rcl_message_type_support_t foreign_{};
    };

} // namespace

// The acceptance case of astra_rcl_publish_serialized: the bytes leave and arrive
// unchanged, and the envelope carries the publisher's type identity.
TEST_F(PublishSerializedTest, BytesArriveByteForByteWithThePublisherIdentity)
{
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_subscription_init(&subscription_, &node_, &type_support_, kTopic, nullptr, 4))
        << LastError();
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_publisher_init(&publisher_, &node_, &type_support_, kTopic, nullptr))
        << LastError();

    const std::vector<std::uint8_t> outgoing = Payload();
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_publish_serialized(&publisher_, outgoing.data(), outgoing.size()))
        << LastError();

    astra_rcl_sample_t sample{};
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_sample_init(&sample, nullptr)) << LastError();
    std::vector<std::uint8_t> received;
    std::string type_name;
    std::string schema_hash;
    std::int64_t sequence = 0;
    bool taken = false;
    {
        const astra_rcl_ret_t status = astra_rcl_take_serialized(&subscription_, &sample, &taken);
        EXPECT_EQ(ASTRA_RCL_RET_OK, status) << LastError();
        if (taken)
        {
            ASSERT_NE(nullptr, sample.payload.buffer);
            received.assign(sample.payload.buffer, sample.payload.buffer + sample.payload.size);
            ASSERT_NE(nullptr, sample.type_name);
            ASSERT_NE(nullptr, sample.schema_hash);
            type_name = sample.type_name;
            schema_hash = sample.schema_hash;
            sequence = sample.sequence_number;
        }
    }
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_sample_fini(&sample));

    ASSERT_TRUE(taken) << "the published bytes must arrive";
    EXPECT_EQ(outgoing.size(), received.size());
    EXPECT_EQ(0, std::memcmp(outgoing.data(), received.data(), outgoing.size()))
        << "the payload must cross the ABI unchanged, including NUL and 0xff bytes";
    EXPECT_EQ(kVehicleStateTypeName, type_name) << "the envelope carries the publisher's type name";
    EXPECT_EQ(kVehicleStateSchemaHash, schema_hash) << "and its schema hash; rcl never invents one";
    EXPECT_EQ(1, sequence) << "the serialized path shares the publisher's sequence counter";
}

// The python half of the type guard: bytes published under one identity must be
// dropped by a reader of another identity, exactly like a serialized message.
TEST_F(PublishSerializedTest, ForeignIdentityIsDroppedByTheTypeGuard)
{
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_subscription_init(&subscription_, &node_, &foreign_, kTopic, nullptr, 4))
        << LastError();
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_publisher_init(&publisher_, &node_, &type_support_, kTopic, nullptr))
        << LastError();

    const std::vector<std::uint8_t> outgoing = Payload();
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_publish_serialized(&publisher_, outgoing.data(), outgoing.size()))
        << LastError();

    astra_rcl_sample_t sample{};
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_sample_init(&sample, nullptr)) << LastError();
    bool taken = true;
    const astra_rcl_ret_t status = astra_rcl_take_serialized(&subscription_, &sample, &taken);
    static_cast<void>(astra_rcl_sample_fini(&sample));

    EXPECT_EQ(ASTRA_RCL_RET_MESSAGE_TYPE_MISMATCH, status)
        << "publish_serialized must not open a way around the rcl half of the type guard";
    EXPECT_FALSE(taken) << "a mismatched sample is never reported as taken";
    const std::string error = LastError();
    EXPECT_NE(std::string::npos, error.find(kOtherSchemaHash)) << error;
}

// An empty payload is a valid message of zero bytes, not an error.
TEST_F(PublishSerializedTest, EmptyPayloadIsAValidMessage)
{
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_subscription_init(&subscription_, &node_, &type_support_, kTopic, nullptr, 4))
        << LastError();
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_publisher_init(&publisher_, &node_, &type_support_, kTopic, nullptr))
        << LastError();

    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_publish_serialized(&publisher_, nullptr, 0)) << LastError();

    astra_rcl_sample_t sample{};
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_sample_init(&sample, nullptr)) << LastError();
    bool taken = false;
    EXPECT_EQ(ASTRA_RCL_RET_OK, astra_rcl_take_serialized(&subscription_, &sample, &taken)) << LastError();
    EXPECT_TRUE(taken) << "a zero byte message is still a message";
    EXPECT_EQ(0U, sample.payload.size);
    EXPECT_EQ(ASTRA_RCL_RET_OK, astra_rcl_sample_fini(&sample));
}

// A caller mistake must be refused instead of read through: a null buffer with a
// non-zero size would be an out of bounds read inside the ABI.
TEST_F(PublishSerializedTest, NullBufferWithAByteCountIsRejected)
{
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_publisher_init(&publisher_, &node_, &type_support_, kTopic, nullptr))
        << LastError();

    EXPECT_EQ(ASTRA_RCL_RET_INVALID_ARGUMENT, astra_rcl_publish_serialized(&publisher_, nullptr, 8));
    const std::string error = LastError();
    EXPECT_NE(std::string::npos, error.find("publish_serialized")) << error;
    EXPECT_NE(std::string::npos, error.find("null")) << error;
}

TEST_F(PublishSerializedTest, NullAndUninitializedHandlesAreReported)
{
    const std::uint8_t byte = 0;
    EXPECT_EQ(ASTRA_RCL_RET_INVALID_ARGUMENT, astra_rcl_publish_serialized(nullptr, &byte, 1));
    EXPECT_NE(std::string::npos, LastError().find("publisher is null")) << LastError();

    astra_rcl_publisher_t empty{};
    EXPECT_EQ(ASTRA_RCL_RET_NOT_INITIALIZED, astra_rcl_publish_serialized(&empty, &byte, 1));
    EXPECT_NE(std::string::npos, LastError().find("not initialized")) << LastError();
}

// A finished publisher keeps refusing, exactly as astra_rcl_publish does.
TEST_F(PublishSerializedTest, FinishedPublisherIsNotInitialized)
{
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_publisher_init(&publisher_, &node_, &type_support_, kTopic, nullptr))
        << LastError();
    const std::vector<std::uint8_t> outgoing = Payload();
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_publisher_fini(&publisher_)) << LastError();

    EXPECT_EQ(ASTRA_RCL_RET_NOT_INITIALIZED,
              astra_rcl_publish_serialized(&publisher_, outgoing.data(), outgoing.size()));
    EXPECT_FALSE(LastError().empty());
}
