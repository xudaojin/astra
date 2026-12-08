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
// Executor behaviour: callbacks run, keep their order, exceptions are captured
// and the loop stops on cancel (docs/design/astra_rclcpp.md §3.5, §4.4).

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "astra/test/rclcpp/v1/gear_report.hpp"
#include "astra/test/rclcpp/v1/vehicle_state.hpp"
#include "rclcpp_test_support.hpp"

namespace
{

    using astra::rclcpp::Context;
    using astra::rclcpp::Node;
    using astra::rclcpp::QoS;
    using astra::rclcpp::RCLError;
    using astra::rclcpp::SingleThreadedExecutor;
    using astra::test::rclcpp::v1::VehicleState;

    constexpr std::uint32_t kDomain = 3;

    VehicleState MakeState(double speed)
    {
        VehicleState message;
        message.speed_mps = speed;
        return message;
    }

    class ExecutorTest : public ::testing::Test
    {
    protected:
        static void SetUpTestSuite() { context_ = astra_rclcpp_test::MakeContext(kDomain); }
        static void TearDownTestSuite() { context_.reset(); }

        static Context::SharedPtr context_;
    };

    Context::SharedPtr ExecutorTest::context_;

    TEST_F(ExecutorTest, CallbacksRunInPublishOrder)
    {
        auto node = Node::make_shared("order", "/test", context_);
        auto publisher = node->create_publisher<VehicleState>("/test/order", QoS(10));

        std::mutex mutex;
        std::vector<double> order;
        auto subscription = node->create_subscription<VehicleState>(
            "/test/order", QoS(10),
            [&](std::shared_ptr<const VehicleState> message)
            {
                std::lock_guard<std::mutex> lock(mutex);
                order.push_back(message->speed_mps);
            },
            astra_rclcpp_test::IntraProcessSubscription());

        SingleThreadedExecutor executor(context_);
        executor.add_node(node);

        for (int index = 0; index < 5; ++index)
        {
            publisher->publish(MakeState(static_cast<double>(index)));
        }
        ASSERT_TRUE(astra_rclcpp_test::SpinUntil(executor,
                                                 [&]
                                                 {
                                                     std::lock_guard<std::mutex> lock(mutex);
                                                     return order.size() == 5;
                                                 }));
        const std::vector<double> expected{0.0, 1.0, 2.0, 3.0, 4.0};
        EXPECT_EQ(order, expected);
        EXPECT_EQ(executor.callback_count(), 5U);
    }

    TEST_F(ExecutorTest, ThrowingCallbackIsCapturedAndTheLoopContinues)
    {
        auto node = Node::make_shared("throwing", "/test", context_);
        auto publisher = node->create_publisher<VehicleState>("/test/throwing", QoS(10));

        std::mutex mutex;
        std::vector<double> delivered;
        auto subscription = node->create_subscription<VehicleState>(
            "/test/throwing", QoS(10),
            [&](std::shared_ptr<const VehicleState> message)
            {
                if (message->speed_mps == 2.0)
                {
                    throw std::runtime_error("callback failure");
                }
                std::lock_guard<std::mutex> lock(mutex);
                delivered.push_back(message->speed_mps);
            },
            astra_rclcpp_test::IntraProcessSubscription());

        SingleThreadedExecutor executor(context_);
        executor.add_node(node);

        std::atomic<int> reported{0};
        std::string reported_source;
        executor.set_exception_handler(
            [&](const std::exception_ptr& failure, const std::string& source)
            {
                try
                {
                    std::rethrow_exception(failure);
                }
                catch (const std::exception& error)
                {
                    reported_source = std::string(error.what()) + " @ " + source;
                }
                reported.fetch_add(1);
            });

        for (int index = 0; index < 5; ++index)
        {
            publisher->publish(MakeState(static_cast<double>(index)));
        }
        // Nothing may escape spin_once(): the failure is reported, not propagated.
        ASSERT_NO_THROW(astra_rclcpp_test::SpinUntil(executor,
                                                     [&]
                                                     {
                                                         std::lock_guard<std::mutex> lock(mutex);
                                                         return delivered.size() == 4;
                                                     }));
        EXPECT_EQ(reported.load(), 1);
        EXPECT_NE(reported_source.find("callback failure"), std::string::npos) << reported_source;
        EXPECT_NE(reported_source.find("/test/throwing"), std::string::npos) << reported_source;
        EXPECT_EQ(executor.exception_count(), 1U);
        EXPECT_EQ(executor.callback_count(), 4U);
        const std::vector<double> expected{0.0, 1.0, 3.0, 4.0};
        std::lock_guard<std::mutex> lock(mutex);
        EXPECT_EQ(delivered, expected) << "the callbacks after the throwing one still run";
    }

    TEST_F(ExecutorTest, SpinOnceReturnsZeroOnTimeout)
    {
        auto node = Node::make_shared("timeout", "/test", context_);
        SingleThreadedExecutor executor(context_);
        executor.add_node(node);
        const auto begin = std::chrono::steady_clock::now();
        const std::size_t executed = executor.spin_once(std::chrono::milliseconds(20));
        const auto elapsed = std::chrono::steady_clock::now() - begin;
        EXPECT_EQ(executed, 0U);
        EXPECT_GE(elapsed, std::chrono::milliseconds(15));
    }

    TEST_F(ExecutorTest, CancelStopsABlockedSpin)
    {
        auto node = Node::make_shared("cancel", "/test", context_);
        auto subscription = node->create_subscription<VehicleState>("/test/cancel", QoS(10),
                                                                    [](std::shared_ptr<const VehicleState>) {});

        SingleThreadedExecutor executor(context_);
        executor.add_node(node);

        std::mutex mutex;
        std::condition_variable finished;
        bool returned = false;
        std::thread spinner(
            [&]()
            {
                executor.spin();
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    returned = true;
                }
                finished.notify_all();
            });
        ASSERT_TRUE(
            astra_rclcpp_test::WaitFor([&] { return executor.is_spinning(); }, std::chrono::milliseconds(5000)));
        executor.cancel();
        {
            std::unique_lock<std::mutex> lock(mutex);
            EXPECT_TRUE(finished.wait_for(lock, std::chrono::seconds(5), [&] { return returned; }))
                << "spin() must return after cancel()";
        }
        spinner.join();
    }

    TEST_F(ExecutorTest, SpinningTwiceIsRejected)
    {
        auto node = Node::make_shared("double_spin", "/test", context_);
        SingleThreadedExecutor executor(context_);
        executor.add_node(node);

        std::mutex mutex;
        std::condition_variable finished;
        bool returned = false;
        std::thread spinner(
            [&]()
            {
                executor.spin();
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    returned = true;
                }
                finished.notify_all();
            });
        ASSERT_TRUE(
            astra_rclcpp_test::WaitFor([&] { return executor.is_spinning(); }, std::chrono::milliseconds(5000)));
        EXPECT_THROW(executor.spin_once(std::chrono::milliseconds(1)), RCLError);
        executor.cancel();
        {
            std::unique_lock<std::mutex> lock(mutex);
            EXPECT_TRUE(finished.wait_for(lock, std::chrono::seconds(5), [&] { return returned; }));
        }
        spinner.join();
    }

} // namespace
