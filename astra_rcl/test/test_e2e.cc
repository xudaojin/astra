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

#include <chrono>
#include <cstdint>
#include <deque>
#include <string>
#include <thread>

#include "astra/rcl/context.hpp"
#include "astra/rcl/errors.hpp"
#include "astra/rcl/node.hpp"
#include "astra/rcl/publisher.hpp"
#include "astra/rcl/subscription.hpp"

#include "protobuf_type_support.hpp"
#include "rcl_test_support.hpp"

namespace
{

    using astra_rcl_test::kCycloneBackendPath;
    using astra_rcl_test::kVehicleStateSchemaHash;
    using astra_rcl_test::kVehicleStateTypeName;
    using astra_rcl_test::LastError;
    using astra_rcl_test::OptionsFor;
    using astra_rcl_test::VehicleState;

    constexpr std::uint32_t kTestDomain = 91;
    constexpr std::chrono::milliseconds kDeliveryBudget(8000);
    constexpr std::chrono::milliseconds kPollSlice(10);

    /// An end to end run over the real Cyclone DDS backend this build produced.
    class CycloneEndToEndTest : public ::testing::Test
    {
    protected:
        void SetUp() override
        {
            type_support_ = astra_rcl_test::Make<VehicleState>(kVehicleStateTypeName, kVehicleStateSchemaHash);
            const astra_rcl_init_options_t options =
                OptionsFor(ASTRA_RCL_DEFAULT_BACKEND_NAME, kCycloneBackendPath, kTestDomain);
            ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_init_context(&context_, &options)) << LastError();
            ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_node_init(&node_, "end_to_end", "/rcl", &context_)) << LastError();
        }

        void TearDown() override
        {
            for (auto& subscription : subscriptions_)
            {
                static_cast<void>(astra_rcl_subscription_fini(&subscription));
            }
            for (auto& publisher : publishers_)
            {
                static_cast<void>(astra_rcl_publisher_fini(&publisher));
            }
            static_cast<void>(astra_rcl_node_fini(&node_));
            static_cast<void>(astra_rcl_shutdown_context(&context_));
        }

        astra_rcl_publisher_t& AddPublisher(const char* topic, const astra_rcl_qos_t* qos)
        {
            publishers_.emplace_back();
            EXPECT_EQ(ASTRA_RCL_RET_OK,
                      astra_rcl_publisher_init(&publishers_.back(), &node_, &type_support_, topic, qos))
                << LastError();
            return publishers_.back();
        }

        astra_rcl_subscription_t& AddSubscription(const char* topic, const astra_rcl_qos_t* qos)
        {
            subscriptions_.emplace_back();
            EXPECT_EQ(ASTRA_RCL_RET_OK,
                      astra_rcl_subscription_init(&subscriptions_.back(), &node_, &type_support_, topic, qos, 16))
                << LastError();
            return subscriptions_.back();
        }

        /// Publish @p message once and then keep re-publishing it while polling, because a
        /// volatile (the default) reader only sees what was sent after it matched.
        bool PublishUntilTaken(astra_rcl_publisher_t* publisher, astra_rcl_subscription_t* subscription,
                               const VehicleState& message, VehicleState* received)
        {
            const auto deadline = std::chrono::steady_clock::now() + kDeliveryBudget;
            while (std::chrono::steady_clock::now() < deadline)
            {
                if (astra_rcl_publish(publisher, &message) != ASTRA_RCL_RET_OK)
                {
                    ADD_FAILURE() << "publish failed: " << LastError();
                    return false;
                }
                std::this_thread::sleep_for(kPollSlice);
                bool taken = false;
                if (astra_rcl_take(subscription, received, &taken) != ASTRA_RCL_RET_OK)
                {
                    ADD_FAILURE() << "take failed: " << LastError();
                    return false;
                }
                if (taken)
                {
                    return true;
                }
            }
            return false;
        }

        astra_rcl_context_t context_{};
        astra_rcl_node_t node_{};
        astra_rcl_message_type_support_t type_support_{};
        // deque, not vector: the tests keep references to entries while adding more,
        // and only a deque keeps them valid across push_back.
        std::deque<astra_rcl_publisher_t> publishers_;
        std::deque<astra_rcl_subscription_t> subscriptions_;
    };

} // namespace

// Acceptance criterion 2: a real round trip through Cyclone DDS with a real
// Protobuf message, field by field.
TEST_F(CycloneEndToEndTest, PublishesAndTakesAProtobufMessage)
{
    astra_rcl_publisher_t& publisher = AddPublisher("/rcl/round_trip", nullptr);
    ASSERT_NE(nullptr, publisher.impl);
    astra_rcl_subscription_t& subscription = AddSubscription("/rcl/round_trip", nullptr);
    ASSERT_NE(nullptr, subscription.impl);

    VehicleState outgoing;
    outgoing.set_vehicle_id("astra-rcl-e2e");
    outgoing.set_speed_mps(3.25);
    outgoing.set_stamp_ns(1700000000123456789LL);
    outgoing.add_wheel_speeds(1.5);
    outgoing.add_wheel_speeds(2.5);
    outgoing.add_wheel_speeds(3.5);
    // Adjacent literals keep the two hex escapes from swallowing the next character;
    // the payload is 9 bytes and includes a NUL.
    const std::string binary_payload("\x00\x01"
                                     "binary"
                                     "\xff",
                                     9);
    outgoing.set_payload(binary_payload);

    VehicleState received;
    ASSERT_TRUE(PublishUntilTaken(&publisher, &subscription, outgoing, &received));
    EXPECT_EQ("astra-rcl-e2e", received.vehicle_id());
    EXPECT_DOUBLE_EQ(3.25, received.speed_mps());
    EXPECT_EQ(1700000000123456789LL, received.stamp_ns());
    ASSERT_EQ(3, received.wheel_speeds_size());
    EXPECT_DOUBLE_EQ(1.5, received.wheel_speeds(0));
    EXPECT_DOUBLE_EQ(3.5, received.wheel_speeds(2));
    EXPECT_EQ(outgoing.payload(), received.payload());
}

// A QoS difference must reach the backend instead of being defaulted away.
//
// DDS compatibility is "requested <= offered": a reader that requests RELIABLE can
// never match a BEST_EFFORT writer, while a BEST_EFFORT reader happily matches the
// same writer. A silently defaulted reader would have matched both, so the pair of
// assertions below is what proves the QoS reached the middleware.
TEST_F(CycloneEndToEndTest, RequestedReliabilityReachesTheBackend)
{
    astra_rcl_qos_t best_effort = astra_rcl_qos_default();
    best_effort.reliability = ASTRA_RCL_QOS_RELIABILITY_BEST_EFFORT;
    astra_rcl_qos_t reliable = astra_rcl_qos_default();
    reliable.reliability = ASTRA_RCL_QOS_RELIABILITY_RELIABLE;

    astra_rcl_publisher_t& publisher = AddPublisher("/rcl/qos", &best_effort);
    astra_rcl_subscription_t& requesting_reliable = AddSubscription("/rcl/qos", &reliable);
    astra_rcl_subscription_t& requesting_best_effort = AddSubscription("/rcl/qos", &best_effort);
    ASSERT_NE(nullptr, requesting_reliable.impl);
    ASSERT_NE(nullptr, requesting_best_effort.impl);

    VehicleState outgoing;
    outgoing.set_vehicle_id("qos");

    VehicleState received;
    ASSERT_TRUE(PublishUntilTaken(&publisher, &requesting_best_effort, outgoing, &received))
        << "the best-effort reader must receive from the best-effort writer";
    EXPECT_EQ("qos", received.vehicle_id());

    bool taken = true;
    EXPECT_EQ(ASTRA_RCL_RET_OK, astra_rcl_take(&requesting_reliable, &received, &taken)) << LastError();
    EXPECT_FALSE(taken) << "a reader that requests reliable can never match a best-effort writer";
}

// The matched count is the remote half of the graph and is what rclcpp uses to
// decide whether an out-of-process subscriber still exists. Over the real backend the
// match appears with discovery, so poll with a 2 s budget.
TEST_F(CycloneEndToEndTest, ReportsMatchedSubscriptionsOverTheRealBackend)
{
    astra_rcl_publisher_t& publisher = AddPublisher("/rcl/matched", nullptr);
    ASSERT_NE(nullptr, publisher.impl);
    EXPECT_EQ(0U, astra_rcl_publisher_get_matched_subscriptions(&publisher)) << "no subscriber exists yet";

    astra_rcl_subscription_t& subscription = AddSubscription("/rcl/matched", nullptr);
    ASSERT_NE(nullptr, subscription.impl);

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    std::size_t matched = 0;
    while (std::chrono::steady_clock::now() < deadline)
    {
        matched = astra_rcl_publisher_get_matched_subscriptions(&publisher);
        if (matched >= 1)
        {
            break;
        }
        std::this_thread::sleep_for(kPollSlice);
    }
    EXPECT_GE(matched, 1U) << "the peer subscription never showed up in the matched count";

    EXPECT_EQ(ASTRA_RCL_RET_OK, astra_rcl_subscription_fini(&subscription));
    const auto drop_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (std::chrono::steady_clock::now() < drop_deadline)
    {
        if (astra_rcl_publisher_get_matched_subscriptions(&publisher) == 0)
        {
            break;
        }
        std::this_thread::sleep_for(kPollSlice);
    }
    EXPECT_EQ(0U, astra_rcl_publisher_get_matched_subscriptions(&publisher))
        << "the count must fall back when the peer is finished";
}

// The depth of the history is another dimension the user model promises to forward.
TEST_F(CycloneEndToEndTest, HistoryDepthIsAcceptedAndTheEntityStillWorks)
{
    astra_rcl_qos_t qos = astra_rcl_qos_default();
    qos.history = ASTRA_RCL_QOS_HISTORY_KEEP_LAST;
    qos.depth = 1;
    qos.durability = ASTRA_RCL_QOS_DURABILITY_VOLATILE;
    qos.lifespan_ns = 1000000000LL;

    astra_rcl_publisher_t& publisher = AddPublisher("/rcl/history", &qos);
    astra_rcl_subscription_t& subscription = AddSubscription("/rcl/history", &qos);
    VehicleState outgoing;
    outgoing.set_vehicle_id("depth");
    VehicleState received;
    EXPECT_TRUE(PublishUntilTaken(&publisher, &subscription, outgoing, &received));
    EXPECT_EQ("depth", received.vehicle_id());
}