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
// Callback groups: MutuallyExclusive serializes, Reentrant runs concurrently
// (docs/design/astra_rclcpp.md §3.5, §7.3).

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>

#include "astra/test/rclcpp/v1/gear_report.hpp"
#include "astra/test/rclcpp/v1/vehicle_state.hpp"
#include "rclcpp_test_support.hpp"

namespace
{

    using astra::rclcpp::CallbackGroup;
    using astra::rclcpp::Context;
    using astra::rclcpp::MultiThreadedExecutor;
    using astra::rclcpp::Node;
    using astra::rclcpp::QoS;
    using astra::rclcpp::SubscriptionOptions;
    using astra::test::rclcpp::v1::VehicleState;

    constexpr std::uint32_t kDomain = 4;

    /// How many callbacks of one group ran at the same time.
    struct Concurrency
    {
        std::mutex mutex;
        std::condition_variable entered;
        int inside{0};
        int max_inside{0};
        int arrived{0};
        bool reached{false};

        /// Marks the entry and records the high-water mark of concurrency.
        void Enter()
        {
            std::lock_guard<std::mutex> lock(mutex);
            ++inside;
            if (inside > max_inside)
            {
                max_inside = inside;
            }
            entered.notify_all();
        }

        /// Waits until @p target callbacks met here at the same time.
        ///
        /// The "reached" flag is sticky and nobody leaves before it is set, so the
        /// window cannot close under a slower participant. With a serializing executor
        /// @p target is never reached and every participant waits out @p budget, which
        /// is what Max() then reports as 1.
        void Rendezvous(int target, std::chrono::milliseconds budget)
        {
            std::unique_lock<std::mutex> lock(mutex);
            ++inside;
            ++arrived;
            if (inside > max_inside)
            {
                max_inside = inside;
            }
            if (arrived >= target)
            {
                reached = true;
                entered.notify_all();
            }
            entered.wait_for(lock, budget, [&] { return reached; });
            --inside;
        }

        void Leave()
        {
            std::lock_guard<std::mutex> lock(mutex);
            --inside;
        }

        int Max()
        {
            std::lock_guard<std::mutex> lock(mutex);
            return max_inside;
        }
    };

    class CallbackGroupTest : public ::testing::Test
    {
    protected:
        static void SetUpTestSuite() { context_ = astra_rclcpp_test::MakeContext(kDomain); }
        static void TearDownTestSuite() { context_.reset(); }

        VehicleState MakeState(double speed)
        {
            VehicleState message;
            message.speed_mps = speed;
            return message;
        }

        static Context::SharedPtr context_;
    };

    Context::SharedPtr CallbackGroupTest::context_;

    TEST_F(CallbackGroupTest, ReentrantGroupRunsCallbacksConcurrently)
    {
        auto node = Node::make_shared("reentrant", "/test", context_);
        auto group = CallbackGroup::make_shared(CallbackGroup::Kind::kReentrant);

        Concurrency concurrency;
        auto make_callback = [&concurrency](int /*id*/)
        {
            return [&concurrency](std::shared_ptr<const VehicleState>)
            {
                // Both sides rendezvous: parallel execution returns immediately, a
                // serializing executor makes both wait out the budget and Max() stays 1.
                concurrency.Rendezvous(2, std::chrono::milliseconds(2000));
            };
        };

        SubscriptionOptions options = astra_rclcpp_test::IntraProcessSubscription();
        options.callback_group = group;
        auto subscription_a =
            node->create_subscription<VehicleState>("/test/reentrant_a", QoS(10), make_callback(1), options);
        auto subscription_b =
            node->create_subscription<VehicleState>("/test/reentrant_b", QoS(10), make_callback(2), options);

        auto publisher_a = node->create_publisher<VehicleState>("/test/reentrant_a", QoS(10));
        auto publisher_b = node->create_publisher<VehicleState>("/test/reentrant_b", QoS(10));

        MultiThreadedExecutor executor(context_, 4);
        executor.add_node(node);

        publisher_a->publish(MakeState(1.0));
        publisher_b->publish(MakeState(2.0));
        const std::size_t executed = executor.spin_once(std::chrono::milliseconds(500));

        EXPECT_EQ(executed, 2U);
        EXPECT_EQ(concurrency.Max(), 2) << "two callbacks of a Reentrant group must run in parallel";
    }

    TEST_F(CallbackGroupTest, MutuallyExclusiveGroupSerializesItsCallbacks)
    {
        auto node = Node::make_shared("mutually_exclusive", "/test", context_);
        auto group = CallbackGroup::make_shared(CallbackGroup::Kind::kMutuallyExclusive);

        Concurrency concurrency;
        auto make_callback = [&concurrency](std::shared_ptr<const VehicleState>)
        {
            concurrency.Enter();
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            concurrency.Leave();
        };

        SubscriptionOptions options = astra_rclcpp_test::IntraProcessSubscription();
        options.callback_group = group;
        auto subscription_a = node->create_subscription<VehicleState>("/test/mutex_a", QoS(10), make_callback, options);
        auto subscription_b = node->create_subscription<VehicleState>("/test/mutex_b", QoS(10), make_callback, options);

        auto publisher_a = node->create_publisher<VehicleState>("/test/mutex_a", QoS(10));
        auto publisher_b = node->create_publisher<VehicleState>("/test/mutex_b", QoS(10));

        MultiThreadedExecutor executor(context_, 4);
        executor.add_node(node);

        publisher_a->publish(MakeState(1.0));
        publisher_b->publish(MakeState(2.0));
        const std::size_t executed = executor.spin_once(std::chrono::milliseconds(1000));

        EXPECT_EQ(executed, 2U);
        EXPECT_EQ(concurrency.Max(), 1) << "callbacks of one MutuallyExclusive group never overlap";
    }

    TEST_F(CallbackGroupTest, TheDefaultGroupOfANodeIsMutuallyExclusive)
    {
        auto node = Node::make_shared("default_group", "/test", context_);
        ASSERT_NE(node->default_callback_group(), nullptr);
        EXPECT_FALSE(node->default_callback_group()->is_reentrant());

        Concurrency concurrency;
        auto make_callback = [&concurrency](std::shared_ptr<const VehicleState>)
        {
            concurrency.Enter();
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            concurrency.Leave();
        };

        auto subscription_a = node->create_subscription<VehicleState>("/test/default_a", QoS(10), make_callback,
                                                                      astra_rclcpp_test::IntraProcessSubscription());
        auto subscription_b = node->create_subscription<VehicleState>("/test/default_b", QoS(10), make_callback,
                                                                      astra_rclcpp_test::IntraProcessSubscription());
        auto publisher_a = node->create_publisher<VehicleState>("/test/default_a", QoS(10));
        auto publisher_b = node->create_publisher<VehicleState>("/test/default_b", QoS(10));

        MultiThreadedExecutor executor(context_, 4);
        executor.add_node(node);
        publisher_a->publish(MakeState(1.0));
        publisher_b->publish(MakeState(2.0));
        EXPECT_EQ(executor.spin_once(std::chrono::milliseconds(1000)), 2U);
        EXPECT_EQ(concurrency.Max(), 1) << "without an explicit group, the callbacks of one node must not overlap";
    }

} // namespace
