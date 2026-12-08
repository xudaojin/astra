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
// The ROS 2 idioms of the public API (docs/design/astra_rclcpp.md §3.7): a Node
// subclass that creates its entities in the constructor, get_logger(), the depth
// overloads create_publisher<T>(topic, 10) / create_subscription<T>(topic, 10, cb),
// and a 500 ms wall timer on a real executor.

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>

#include "astra/test/rclcpp/v1/gear_report.hpp"
#include "astra/test/rclcpp/v1/vehicle_state.hpp"
#include "rclcpp_test_support.hpp"

namespace
{

    using astra::rclcpp::Context;
    using astra::rclcpp::Node;
    using astra::rclcpp::Publisher;
    using astra::rclcpp::QoS;
    using astra::rclcpp::SingleThreadedExecutor;
    using astra::rclcpp::Subscription;
    using astra::rclcpp::Timer;
    using astra::test::rclcpp::v1::VehicleState;

    /// Domains of this suite: 11 for the shared participant, 12 for the case that
    /// shuts its own context down (docs/design/astra_rclcpp.md §7.4).
    constexpr std::uint32_t kDomain = 11;
    constexpr std::uint32_t kSpinDomain = 12;

    VehicleState MakeState(double speed)
    {
        VehicleState message;
        message.speed_mps = speed;
        message.frame_id = "map";
        return message;
    }

    /// A node written the ROS 2 way: derive, create the entities in the constructor,
    /// take the logger from the base class.
    class DerivedNode final : public Node
    {
    public:
        DerivedNode(const std::string& name, Context::SharedPtr node_context) :
            Node(name, "/test", std::move(node_context))
        {
            publisher_ = create_publisher<VehicleState>("/test/derived_node_derived", 10);
            subscription_ = create_subscription<VehicleState>(
                "/test/derived_node_derived", 10,
                [this](std::shared_ptr<const VehicleState> message)
                {
                    last_speed_.store(message->speed_mps, std::memory_order_relaxed);
                    received_.fetch_add(1, std::memory_order_relaxed);
                });
        }

        const Publisher<VehicleState>::SharedPtr& publisher() const noexcept { return publisher_; }

        const Subscription<VehicleState>::SharedPtr& subscription() const noexcept { return subscription_; }

        int received() const noexcept { return received_.load(std::memory_order_relaxed); }

        double last_speed() const noexcept { return last_speed_.load(std::memory_order_relaxed); }

    private:
        Publisher<VehicleState>::SharedPtr publisher_;
        Subscription<VehicleState>::SharedPtr subscription_;
        std::atomic<int> received_{0};
        std::atomic<double> last_speed_{0.0};
    };

    class Ros2StyleTest : public ::testing::Test
    {
    protected:
        static void SetUpTestSuite() { context_ = astra_rclcpp_test::MakeContext(kDomain); }
        static void TearDownTestSuite() { context_.reset(); }

        static Context::SharedPtr context_;
    };

    Context::SharedPtr Ros2StyleTest::context_;

    TEST_F(Ros2StyleTest, DerivedNodeConstructsAndSpinsOverItsOwnEntities)
    {
        auto node = std::make_shared<DerivedNode>("derived_node_derived", context_);

        // std::make_shared<Derived>() hands over a Node::SharedPtr implicitly, which is
        // the type astra::spin() and Executor::add_node() take.
        Node::SharedPtr as_node = node;
        EXPECT_EQ(as_node.get(), node.get());

        EXPECT_EQ(node->name(), std::string("derived_node_derived"));
        EXPECT_STREQ(node->get_logger().name(), node->name().c_str());
        ASSERT_NE(node->publisher(), nullptr);
        ASSERT_NE(node->subscription(), nullptr);
        // create_publisher<T>(topic, 10) built the default profile at that depth.
        EXPECT_EQ(node->publisher()->qos().depth, 10U);
        EXPECT_EQ(node->subscription()->qos().depth, 10U);

        SingleThreadedExecutor executor(context_);
        executor.add_node(as_node);

        ASSERT_TRUE(astra_rclcpp_test::PublishUntil(node->publisher(), executor, MakeState(3.5),
                                                    [&node] { return node->received() >= 1; }))
            << "a topic created with a depth of 10 must carry a sample";
        EXPECT_DOUBLE_EQ(node->last_speed(), 3.5);
    }

    TEST_F(Ros2StyleTest, DepthOverloadsCreateEqualTopicPublisherAndSubscription)
    {
        auto node = Node::make_shared("derived_node_depth", "/test", context_);

        std::atomic<int> received{0};
        VehicleState sample;
        auto publisher = node->create_publisher<VehicleState>("/test/derived_node_depth", 10);
        auto subscription = node->create_subscription<VehicleState>(
            "/test/derived_node_depth", 10,
            [&received, &sample](std::shared_ptr<const VehicleState> message)
            {
                sample = *message;
                received.fetch_add(1, std::memory_order_relaxed);
            });
        EXPECT_EQ(publisher->qos().depth, 10U);
        EXPECT_EQ(subscription->qos().depth, 10U);

        SingleThreadedExecutor executor(context_);
        executor.add_node(node);

        ASSERT_TRUE(astra_rclcpp_test::PublishUntil(publisher, executor, MakeState(12.25),
                                                    [&received] { return received.load() >= 1; }));
        EXPECT_EQ(sample.speed_mps, 12.25);
        EXPECT_EQ(sample.frame_id, std::string("map"));
    }

    TEST_F(Ros2StyleTest, FactoryAndQosSpellingsStillWork)
    {
        // Regression: the two factory names and the explicit QoS overloads of the
        // pre-ROS 2 API must keep compiling and delivering.
        auto node = Node::make_shared("derived_node_regression", "/test", context_);
        auto other = astra::rclcpp::Node::make_shared("derived_node_regression_alias", "/test", context_);
        EXPECT_EQ(other->name(), std::string("derived_node_regression_alias"));

        std::atomic<int> received{0};
        auto publisher = node->create_publisher<VehicleState>("/test/derived_node_regression", QoS(10));
        auto subscription = node->create_subscription<VehicleState>(
            "/test/derived_node_regression", QoS(10),
            [&received](const VehicleState& message)
            {
                EXPECT_EQ(message.frame_id, std::string("map"));
                received.fetch_add(1, std::memory_order_relaxed);
            },
            astra_rclcpp_test::IntraProcessSubscription());

        SingleThreadedExecutor executor(context_);
        executor.add_node(node);
        publisher->publish(MakeState(1.5));
        ASSERT_TRUE(astra_rclcpp_test::SpinUntil(executor, [&received] { return received.load() >= 1; }));
    }

    /// A 500 ms wall timer that shuts its own context down on the third tick, so the
    /// test measures a real spin() rather than a hand-driven loop.
    class WallTimerNode final : public Node
    {
    public:
        WallTimerNode(const std::string& name, Context::SharedPtr node_context) :
            Node(name, "/test", std::move(node_context))
        {
            started_ = std::chrono::steady_clock::now();
            timer_ = create_wall_timer(std::chrono::milliseconds(500), [this] { OnTick(); });
            // A test that never reaches three ticks must fail instead of hanging.
            watchdog_ = create_wall_timer(std::chrono::seconds(4),
                                          [this]
                                          {
                                              watchdog_->cancel();
                                              context()->shutdown();
                                          });
        }

        int ticks() const noexcept { return ticks_.load(std::memory_order_relaxed); }

        std::chrono::milliseconds elapsed() const noexcept { return elapsed_; }

    private:
        void OnTick()
        {
            const int tick = ticks_.fetch_add(1, std::memory_order_relaxed) + 1;
            if (tick < 3)
            {
                return;
            }
            elapsed_ = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() -
                                                                            started_);
            // Cancel before the context goes away: the timer is re-armed after this
            // callback returns and must not touch a finished handle. Then end the loop
            // the way a ROS 2 program does.
            timer_->cancel();
            watchdog_->cancel();
            context()->shutdown();
        }

        Timer::SharedPtr timer_;
        Timer::SharedPtr watchdog_;
        std::chrono::steady_clock::time_point started_;
        std::chrono::milliseconds elapsed_{0};
        std::atomic<int> ticks_{0};
    };

    TEST(Ros2StyleSpin, WallTimerOfADerivedNodeFiresThreeTimesWithinTwoSeconds)
    {
        Context::SharedPtr context = astra_rclcpp_test::MakeContext(kSpinDomain);
        auto node = std::make_shared<WallTimerNode>("derived_node_timer", context);
        EXPECT_STREQ(node->get_logger().name(), "derived_node_timer");

        // Returns when the callback shuts the context down.
        astra::spin(node);

        EXPECT_GE(node->ticks(), 3) << "a 500 ms timer must fire at least three times";
        EXPECT_LT(node->elapsed().count(), 2000) << "three ticks must fit in two seconds";
        EXPECT_FALSE(context->is_valid());
        context.reset();
    }

} // namespace
