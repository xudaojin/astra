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

#include <string>

#include "astra/rcl/context.hpp"
#include "astra/rcl/errors.hpp"
#include "astra/rcl/node.hpp"
#include "astra/rcl/publisher.hpp"
#include "astra/rcl/subscription.hpp"
#include "astra/rcl/type_support.hpp"

#include "protobuf_type_support.hpp"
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
    using astra_rcl_test::VehicleState;

    constexpr std::uint32_t kTestDomain = 94;
    constexpr char kTopic[] = "/rcl/mismatch";

    /// The sample the publisher of another type identity sends.
    VehicleState MakeReport(const std::string& vehicle_id)
    {
        VehicleState message;
        message.set_vehicle_id(vehicle_id);
        message.set_speed_mps(12.5);
        return message;
    }

    class TakeMismatchTest : public ::testing::Test
    {
    protected:
        void SetUp() override
        {
            options_ = OptionsFor(kFakeBackendName, kFakeBackendPath, kTestDomain);
            ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_init_context(&context_, &options_)) << LastError();
            ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_node_init(&node_, "mismatch", "/rcl", &context_)) << LastError();
            subscribed_ = astra_rcl_test::Make<VehicleState>(kVehicleStateTypeName, kVehicleStateSchemaHash);
            foreign_ = astra_rcl_test::Make<VehicleState>(kVehicleStateTypeName, kOtherSchemaHash);
        }

        void TearDown() override
        {
            static_cast<void>(astra_rcl_subscription_fini(&subscription_));
            static_cast<void>(astra_rcl_publisher_fini(&publisher_));
            static_cast<void>(astra_rcl_node_fini(&node_));
            static_cast<void>(astra_rcl_shutdown_context(&context_));
        }

        astra_rcl_init_options_t options_{};
        astra_rcl_context_t context_{};
        astra_rcl_node_t node_{};
        astra_rcl_publisher_t publisher_{};
        astra_rcl_subscription_t subscription_{};
        astra_rcl_message_type_support_t subscribed_{};
        astra_rcl_message_type_support_t foreign_{};
    };

} // namespace

// The rcl half of docs/02-wire-protocol.md §3: a sample whose schema hash differs
// from the subscription's type support is dropped by astra_rcl_take, reported as
// ASTRA_RCL_RET_MESSAGE_TYPE_MISMATCH, and never reaches the deserializer.
TEST_F(TakeMismatchTest, ForeignSchemaHashIsRejectedAndNothingIsReturned)
{
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_subscription_init(&subscription_, &node_, &subscribed_, kTopic, nullptr, 4))
        << LastError();
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_publisher_init(&publisher_, &node_, &foreign_, kTopic, nullptr))
        << LastError();

    const VehicleState outgoing = MakeReport("from-another-schema");
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_publish(&publisher_, &outgoing)) << LastError();

    VehicleState incoming;
    incoming.set_vehicle_id("untouched");
    bool taken = true;
    EXPECT_EQ(ASTRA_RCL_RET_MESSAGE_TYPE_MISMATCH, astra_rcl_take(&subscription_, &incoming, &taken))
        << "take must report the mismatch, not a silent success";
    EXPECT_FALSE(taken) << "a mismatched sample must never be reported as taken";
    EXPECT_EQ("untouched", incoming.vehicle_id()) << "the deserializer must not run on foreign bytes";

    const std::string error = LastError();
    EXPECT_NE(std::string::npos, error.find("schema")) << error;
    EXPECT_NE(std::string::npos, error.find(kOtherSchemaHash)) << error;
}

TEST_F(TakeMismatchTest, RightIdentityAfterAMismatchStillArrives)
{
    astra_rcl_publisher_t matching{};
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_subscription_init(&subscription_, &node_, &subscribed_, kTopic, nullptr, 4))
        << LastError();
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_publisher_init(&publisher_, &node_, &foreign_, kTopic, nullptr))
        << LastError();
    const VehicleState foreign_sample = MakeReport("foreign");
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_publish(&publisher_, &foreign_sample));

    VehicleState incoming;
    bool taken = true;
    EXPECT_EQ(ASTRA_RCL_RET_MESSAGE_TYPE_MISMATCH, astra_rcl_take(&subscription_, &incoming, &taken));
    EXPECT_FALSE(taken);

    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_publisher_init(&matching, &node_, &subscribed_, kTopic, nullptr))
        << LastError();
    const VehicleState matching_sample = MakeReport("matching");
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_publish(&matching, &matching_sample));
    EXPECT_EQ(ASTRA_RCL_RET_OK, astra_rcl_publish(&matching, &matching_sample));

    // The fake backend delivers in order, so the first take after the mismatch is the
    // foreign sample that was still queued... unless it was already consumed. Take
    // until the matching identity shows up; a foreign one must never be accepted.
    bool received = false;
    for (int attempt = 0; attempt < 4 && !received; ++attempt)
    {
        incoming.Clear();
        taken = false;
        const astra_rcl_ret_t status = astra_rcl_take(&subscription_, &incoming, &taken);
        if (status == ASTRA_RCL_RET_MESSAGE_TYPE_MISMATCH)
        {
            EXPECT_FALSE(taken);
            continue;
        }
        ASSERT_EQ(ASTRA_RCL_RET_OK, status) << LastError();
        if (taken)
        {
            received = true;
            EXPECT_EQ("matching", incoming.vehicle_id());
        }
    }
    EXPECT_TRUE(received) << "a sample of the subscription's own type identity must arrive";
    EXPECT_EQ(ASTRA_RCL_RET_OK, astra_rcl_publisher_fini(&matching));
}

TEST_F(TakeMismatchTest, DeserializeFailureIsReportedAndNothingIsReturned)
{
    astra_rcl_message_type_support_t broken_deserialize = subscribed_;
    broken_deserialize.deserialize = &astra_rcl_test::FailingDeserialize;
    ASSERT_TRUE(astra_rcl_message_type_support_is_valid(&broken_deserialize));

    ASSERT_EQ(ASTRA_RCL_RET_OK,
              astra_rcl_subscription_init(&subscription_, &node_, &broken_deserialize, kTopic, nullptr, 4))
        << LastError();
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_publisher_init(&publisher_, &node_, &subscribed_, kTopic, nullptr))
        << LastError();
    const VehicleState broken_sample = MakeReport("broken");
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_publish(&publisher_, &broken_sample));

    VehicleState incoming;
    bool taken = true;
    EXPECT_EQ(ASTRA_RCL_RET_DESERIALIZE_FAILED, astra_rcl_take(&subscription_, &incoming, &taken));
    EXPECT_FALSE(taken);
    EXPECT_TRUE(incoming.vehicle_id().empty()) << "a failed deserialization must not report a sample";
}

TEST_F(TakeMismatchTest, SerializeFailureSendsNothing)
{
    astra_rcl_message_type_support_t broken_serialize = subscribed_;
    broken_serialize.serialize = &astra_rcl_test::FailingSerialize;
    ASSERT_TRUE(astra_rcl_message_type_support_is_valid(&broken_serialize));

    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_subscription_init(&subscription_, &node_, &subscribed_, kTopic, nullptr, 4))
        << LastError();
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_publisher_init(&publisher_, &node_, &broken_serialize, kTopic, nullptr))
        << LastError();

    const VehicleState lost_sample = MakeReport("lost");
    EXPECT_EQ(ASTRA_RCL_RET_SERIALIZE_FAILED, astra_rcl_publish(&publisher_, &lost_sample));
    EXPECT_NE(std::string::npos, LastError().find("serialize")) << LastError();

    VehicleState incoming;
    bool taken = false;
    EXPECT_EQ(ASTRA_RCL_RET_OK, astra_rcl_take(&subscription_, &incoming, &taken));
    EXPECT_FALSE(taken) << "nothing may be delivered when serialization failed";
}

TEST(RetToString, NamesEveryCode)
{
    EXPECT_STREQ("ASTRA_RCL_RET_OK", astra_rcl_ret_to_string(ASTRA_RCL_RET_OK));
    EXPECT_STREQ("ASTRA_RCL_RET_MESSAGE_TYPE_MISMATCH", astra_rcl_ret_to_string(ASTRA_RCL_RET_MESSAGE_TYPE_MISMATCH));
    EXPECT_STREQ("ASTRA_RCL_RET_INVALID_STATE", astra_rcl_ret_to_string(ASTRA_RCL_RET_INVALID_STATE));
    EXPECT_STREQ("ASTRA_RCL_RET_UNKNOWN", astra_rcl_ret_to_string(static_cast<astra_rcl_ret_t>(999)));
    EXPECT_NE(nullptr, astra_rcl_get_error_string());
}