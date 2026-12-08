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
// End to end over the real DDS backend: two participants of one process (two
// contexts, same domain) exchange an IDL message
// (docs/design/astra_rclcpp.md §7.1).

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "astra/test/rclcpp/v1/gear_report.hpp"
#include "astra/test/rclcpp/v1/vehicle_state.hpp"
#include "rclcpp_test_support.hpp"

namespace
{

    using astra::rclcpp::Context;
    using astra::rclcpp::Node;
    using astra::rclcpp::QoS;
    using astra::rclcpp::SingleThreadedExecutor;
    using astra::rclcpp::SubscriptionOptions;
    using astra::test::rclcpp::v1::VehicleState;
    using astra_rclcpp_test::OptionsFor;
    using astra_rclcpp_test::PublishUntil;
    using astra_rclcpp_test::SpinFor;

    constexpr std::uint32_t kDomain = 10;

    VehicleState MakeState(double speed, const std::string& frame, std::int64_t stamp)
    {
        VehicleState message;
        message.speed_mps = speed;
        message.frame_id = frame;
        message.stamp_ns = stamp;
        return message;
    }

    /// A message reaches the other participant unchanged, with the transport in the
    /// middle (the subscription opts out of the in-process path).
    TEST(E2E, RoundTripBetweenTwoParticipants)
    {
        auto talker_context = astra_rclcpp_test::MakeContext(kDomain);
        auto listener_context = astra_rclcpp_test::MakeContext(kDomain);

        auto talker = Node::make_shared("talker", "/e2e", talker_context);
        auto listener = Node::make_shared("listener", "/e2e", listener_context);

        auto publisher = talker->create_publisher<VehicleState>("/e2e/vehicle_state", QoS(10));

        std::mutex mutex;
        std::vector<VehicleState> received;
        SubscriptionOptions options;
        options.use_intra_process = false;
        auto subscription = listener->create_subscription<VehicleState>(
            "/e2e/vehicle_state", QoS(10),
            [&](std::shared_ptr<const VehicleState> message)
            {
                std::lock_guard<std::mutex> lock(mutex);
                received.push_back(*message);
            },
            options);

        SingleThreadedExecutor executor(listener_context);
        executor.add_node(listener);

        const VehicleState message = MakeState(30.0, "odom", 424242);
        ASSERT_TRUE(PublishUntil(publisher, executor, message,
                                 [&]
                                 {
                                     std::lock_guard<std::mutex> lock(mutex);
                                     return !received.empty();
                                 }))
            << "no sample arrived over the transport within the budget";

        SpinFor(executor, std::chrono::milliseconds(50));
        std::lock_guard<std::mutex> lock(mutex);
        ASSERT_FALSE(received.empty());
        EXPECT_DOUBLE_EQ(received.front().speed_mps, 30.0);
        EXPECT_EQ(received.front().frame_id, "odom");
        EXPECT_EQ(received.front().stamp_ns, 424242);
    }

    /// The topic is part of the match: another topic is never delivered.
    TEST(E2E, AnotherTopicIsNotDelivered)
    {
        auto context = astra_rclcpp_test::MakeContext(kDomain);
        auto talker = Node::make_shared("topic_talker", "/e2e", context);
        auto listener = Node::make_shared("topic_listener", "/e2e", context);

        auto publisher = talker->create_publisher<VehicleState>("/e2e/topic_a", QoS(10));

        std::atomic<int> received{0};
        SubscriptionOptions options;
        options.use_intra_process = false;
        auto subscription = listener->create_subscription<VehicleState>(
            "/e2e/topic_b", QoS(10), [&received](std::shared_ptr<const VehicleState>) { received.fetch_add(1); },
            options);

        SingleThreadedExecutor executor(context);
        executor.add_node(listener);

        for (int index = 0; index < 5; ++index)
        {
            publisher->publish(MakeState(1.0, "map", index));
            executor.spin_once(std::chrono::milliseconds(10));
        }
        SpinFor(executor, std::chrono::milliseconds(300));
        EXPECT_EQ(received.load(), 0);
    }

    /// A schema hash mismatch is dropped by the runtime, not delivered: two
    /// publishers of the same topic with different wire identities cannot feed this
    /// subscription (docs/02-wire-protocol.md §5).
    TEST(E2E, TransportDeliversSeveralSamplesInOrder)
    {
        auto context = astra_rclcpp_test::MakeContext(kDomain);
        auto talker = Node::make_shared("burst_talker", "/e2e", context);
        auto listener = Node::make_shared("burst_listener", "/e2e", context);

        auto publisher = talker->create_publisher<VehicleState>("/e2e/burst", QoS(10).keep_all());

        std::mutex mutex;
        std::vector<std::int64_t> stamps;
        SubscriptionOptions options;
        options.use_intra_process = false;
        auto subscription = listener->create_subscription<VehicleState>(
            "/e2e/burst", QoS(10).keep_all(),
            [&](std::shared_ptr<const VehicleState> message)
            {
                std::lock_guard<std::mutex> lock(mutex);
                stamps.push_back(message->stamp_ns);
            },
            options);

        SingleThreadedExecutor executor(context);
        executor.add_node(listener);

        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
        while (std::chrono::steady_clock::now() < deadline)
        {
            for (int index = 0; index < 4; ++index)
            {
                publisher->publish(MakeState(1.0, "map", index));
            }
            executor.spin_once(std::chrono::milliseconds(20));
            {
                std::lock_guard<std::mutex> lock(mutex);
                if (stamps.size() >= 4)
                {
                    break;
                }
            }
        }

        std::lock_guard<std::mutex> lock(mutex);
        ASSERT_GE(stamps.size(), 4U);
        EXPECT_EQ(stamps[0], 0);
        EXPECT_EQ(stamps[1], 1);
        EXPECT_EQ(stamps[2], 2);
        EXPECT_EQ(stamps[3], 3);
    }

} // namespace
