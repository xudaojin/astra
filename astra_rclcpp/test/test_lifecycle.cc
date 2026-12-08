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
// Lifecycle: init/shutdown, what survives a Node handle, and the rejection of
// objects from another context (docs/design/astra_rclcpp.md §3.6, §5.2).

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

    using astra::rclcpp::Context;
    using astra::rclcpp::Node;
    using astra::rclcpp::QoS;
    using astra::rclcpp::RCLError;
    using astra::rclcpp::SingleThreadedExecutor;
    using astra::test::rclcpp::v1::VehicleState;
    using astra_rclcpp_test::OptionsFor;
    using astra_rclcpp_test::SpinUntil;

    constexpr std::uint32_t kDomain = 6;

    VehicleState MakeState(double speed)
    {
        VehicleState message;
        message.speed_mps = speed;
        return message;
    }

    /// Cases whose subject is a node or an executor share one participant: every
    /// participant creation is one more bind of an ephemeral DDS port, and this
    /// suite already needs three (see astra_rclcpp_test::MakeContext). The cases that
    /// are *about* a context create their own.
    class LifecycleTest : public ::testing::Test
    {
    protected:
        static void SetUpTestSuite() { context_ = astra_rclcpp_test::MakeContext(kDomain); }
        static void TearDownTestSuite() { context_.reset(); }

        static astra::rclcpp::Context::SharedPtr context_;
    };

    astra::rclcpp::Context::SharedPtr LifecycleTest::context_;

    TEST(Lifecycle, RepeatedShutdownIsIdempotent)
    {
        ASSERT_TRUE(astra::init(0, nullptr)) << astra::rclcpp::last_error_message();
        EXPECT_TRUE(astra::ok());
        auto node = astra::Node::make_shared("lifecycle_node");
        EXPECT_TRUE(astra::shutdown());
        EXPECT_FALSE(astra::ok());
        EXPECT_FALSE(node->is_valid());
        EXPECT_TRUE(astra::shutdown()) << "shutdown() is idempotent";
        EXPECT_FALSE(astra::ok());
    }

    TEST_F(LifecycleTest, PublisherOutlivesItsNodeHandle)
    {
        auto context = context_;
        auto publisher_node = Node::make_shared("publisher_node", "/test", context);
        auto subscriber_node = Node::make_shared("subscriber_node", "/test", context);

        auto publisher = publisher_node->create_publisher<VehicleState>("/test/survives", QoS(10));

        std::atomic<int> received{0};
        double speed = 0.0;
        auto subscription = subscriber_node->create_subscription<VehicleState>(
            "/test/survives", QoS(10),
            [&](std::shared_ptr<const VehicleState> message)
            {
                speed = message->speed_mps;
                received.fetch_add(1);
            },
            astra_rclcpp_test::IntraProcessSubscription());

        SingleThreadedExecutor executor(context);
        executor.add_node(subscriber_node);

        // The handle is dropped, the publisher keeps the node state alive (§3.6).
        publisher_node.reset();
        publisher->publish(MakeState(17.0));

        ASSERT_TRUE(SpinUntil(executor, [&received] { return received.load() == 1; }));
        EXPECT_DOUBLE_EQ(speed, 17.0);
    }

    TEST(Lifecycle, PublishAfterShutdownThrows)
    {
        ASSERT_TRUE(astra::init(0, nullptr)) << astra::rclcpp::last_error_message();
        auto node = astra::Node::make_shared("after_shutdown");
        auto publisher = node->create_publisher<VehicleState>("/test/after_shutdown", astra::QoS(10));
        EXPECT_TRUE(astra::shutdown());

        try
        {
            publisher->publish(VehicleState());
            FAIL() << "publish() on a finished node must throw";
        }
        catch (const RCLError& error)
        {
            EXPECT_EQ(error.code(), ASTRA_RCL_RET_NOT_INITIALIZED);
            EXPECT_NE(std::string(error.what()).find("after_shutdown"), std::string::npos) << error.what();
        }
    }

    TEST_F(LifecycleTest, CreatingAnEntityOnAFinishedNodeThrows)
    {
        auto context = context_;
        auto node = Node::make_shared("finished", "/test", context);
        node->shutdown();
        EXPECT_FALSE(node->is_valid());
        EXPECT_THROW(node->create_publisher<VehicleState>("/test/finished", QoS(10)), RCLError);
        EXPECT_THROW(node->create_subscription<VehicleState>("/test/finished", QoS(10),
                                                             [](std::shared_ptr<const VehicleState>) {}),
                     RCLError);
    }

    TEST(Lifecycle, ContextShutdownFinishesItsNodes)
    {
        auto context = astra_rclcpp_test::MakeContext(kDomain);
        auto node = Node::make_shared("closing", "/test", context);
        auto publisher = node->create_publisher<VehicleState>("/test/closing", QoS(10));
        EXPECT_TRUE(context->is_valid());

        context->shutdown();
        EXPECT_FALSE(context->is_valid());
        EXPECT_FALSE(node->is_valid());
        EXPECT_THROW(publisher->publish(VehicleState()), RCLError);
        context->shutdown();
        EXPECT_FALSE(context->is_valid());
    }

    TEST_F(LifecycleTest, AnExecutorRejectsANodeOfAnotherContext)
    {
        auto context_a = context_;
        auto context_b = astra_rclcpp_test::MakeContext(kDomain);
        auto node_b = Node::make_shared("other_context", "/test", context_b);

        SingleThreadedExecutor executor(context_a);
        try
        {
            executor.add_node(node_b);
            FAIL() << "a node of another context must be rejected";
        }
        catch (const RCLError& error)
        {
            EXPECT_EQ(error.code(), ASTRA_RCL_RET_INVALID_ARGUMENT);
            EXPECT_NE(std::string(error.what()).find("other_context"), std::string::npos) << error.what();
        }
        executor.add_node(Node::make_shared("own_context", "/test", context_a));
        EXPECT_EQ(executor.node_count(), 1U);
    }

    TEST(Lifecycle, ShutdownReturnsFromASpinningExecutor)
    {
        ASSERT_TRUE(astra::init(0, nullptr)) << astra::rclcpp::last_error_message();
        auto node = astra::Node::make_shared("spinning_node");
        auto subscription = node->create_subscription<VehicleState>("/test/spinning", astra::QoS(10),
                                                                    [](std::shared_ptr<const VehicleState>) {});

        auto executor = std::make_shared<SingleThreadedExecutor>(node->context());
        executor->add_node(node);

        std::mutex mutex;
        std::condition_variable finished;
        bool returned = false;
        std::thread spinner(
            [&]()
            {
                executor->spin();
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    returned = true;
                }
                finished.notify_all();
            });
        ASSERT_TRUE(
            astra_rclcpp_test::WaitFor([&] { return executor->is_spinning(); }, std::chrono::milliseconds(5000)));

        EXPECT_TRUE(astra::shutdown());
        {
            std::unique_lock<std::mutex> lock(mutex);
            EXPECT_TRUE(finished.wait_for(lock, std::chrono::seconds(5), [&] { return returned; }))
                << "shutdown() must make a blocked spin() return";
        }
        spinner.join();
        executor.reset();
        EXPECT_FALSE(astra::ok());
    }

} // namespace
