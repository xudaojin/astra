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
// Timers: periods, cancel/reset, a simulation clock and the exception path
// (docs/design/astra_rclcpp.md §3.4, §4.5).

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <string>

#include "astra/clock/simulation_clock.hpp"
#include "astra/test/rclcpp/v1/gear_report.hpp"
#include "astra/test/rclcpp/v1/vehicle_state.hpp"
#include "rclcpp_test_support.hpp"

namespace
{

    using astra::clock::SimulationClock;
    using astra::clock::Time;
    using astra::rclcpp::Context;
    using astra::rclcpp::Node;
    using astra::rclcpp::RCLError;
    using astra::rclcpp::SingleThreadedExecutor;
    using astra::rclcpp::Timer;

    constexpr std::uint32_t kDomain = 5;

    class TimerTest : public ::testing::Test
    {
    protected:
        static void SetUpTestSuite() { context_ = astra_rclcpp_test::MakeContext(kDomain); }
        static void TearDownTestSuite() { context_.reset(); }

        static Context::SharedPtr context_;
    };

    Context::SharedPtr TimerTest::context_;

    TEST_F(TimerTest, WallTimerFiresPeriodically)
    {
        auto node = Node::make_shared("wall_timer", "/test", context_);
        std::atomic<int> ticks{0};
        auto timer = node->create_wall_timer(std::chrono::milliseconds(10), [&ticks] { ticks.fetch_add(1); });
        ASSERT_NE(timer, nullptr);
        EXPECT_EQ(timer->period(), std::chrono::milliseconds(10));

        SingleThreadedExecutor executor(context_);
        executor.add_node(node);

        ASSERT_TRUE(astra_rclcpp_test::SpinUntil(executor, [&ticks] { return ticks.load() >= 3; }));
        EXPECT_GE(ticks.load(), 3);
    }

    TEST_F(TimerTest, CancelStopsFiringAndResetRearms)
    {
        auto node = Node::make_shared("cancel_timer", "/test", context_);
        std::atomic<int> ticks{0};
        auto timer = node->create_wall_timer(std::chrono::milliseconds(10), [&ticks] { ticks.fetch_add(1); });
        SingleThreadedExecutor executor(context_);
        executor.add_node(node);

        ASSERT_TRUE(astra_rclcpp_test::SpinUntil(executor, [&ticks] { return ticks.load() >= 2; }));
        EXPECT_FALSE(timer->is_canceled());
        EXPECT_TRUE(timer->cancel());
        EXPECT_TRUE(timer->is_canceled());
        EXPECT_FALSE(timer->cancel()) << "cancel() is idempotent and reports the second call";

        const int after_cancel = ticks.load();
        astra_rclcpp_test::SpinFor(executor, std::chrono::milliseconds(100));
        EXPECT_EQ(ticks.load(), after_cancel) << "a canceled timer must not fire";

        EXPECT_TRUE(timer->reset());
        EXPECT_FALSE(timer->is_canceled());
        ASSERT_TRUE(
            astra_rclcpp_test::SpinUntil(executor, [&ticks, after_cancel] { return ticks.load() > after_cancel; }));
    }

    TEST_F(TimerTest, SimulationClockDrivesThePeriod)
    {
        auto node = Node::make_shared("sim_timer", "/test", context_);
        auto clock = std::make_shared<SimulationClock>();
        clock->set_time(Time::from_nanoseconds(1000000000));

        std::atomic<int> ticks{0};
        auto timer = node->create_timer(std::chrono::milliseconds(100), [&ticks] { ticks.fetch_add(1); }, clock);
        EXPECT_FALSE(timer->uses_steady_clock());

        SingleThreadedExecutor executor(context_);
        executor.add_node(node);

        // The simulation has not advanced: no callback, whatever the wall clock says.
        astra_rclcpp_test::SpinFor(executor, std::chrono::milliseconds(120));
        EXPECT_EQ(ticks.load(), 0);

        clock->set_time(Time::from_nanoseconds(1000000000 + 150000000));
        ASSERT_TRUE(astra_rclcpp_test::SpinUntil(
            executor, [&ticks] { return ticks.load() == 1; }, std::chrono::milliseconds(3000)));

        // The next period is measured in simulation time, so it does not fire while the
        // simulation is frozen.
        astra_rclcpp_test::SpinFor(executor, std::chrono::milliseconds(100));
        EXPECT_EQ(ticks.load(), 1);

        clock->set_time(Time::from_nanoseconds(1000000000 + 260000000));
        ASSERT_TRUE(astra_rclcpp_test::SpinUntil(
            executor, [&ticks] { return ticks.load() == 2; }, std::chrono::milliseconds(3000)));
    }

    TEST_F(TimerTest, ThrowingCallbackIsCapturedAndTheTimerSurvives)
    {
        auto node = Node::make_shared("throwing_timer", "/test", context_);
        std::atomic<int> attempts{0};
        auto timer = node->create_wall_timer(std::chrono::milliseconds(10),
                                             [&attempts]
                                             {
                                                 attempts.fetch_add(1);
                                                 throw std::runtime_error("timer failure");
                                             });

        SingleThreadedExecutor executor(context_);
        executor.add_node(node);

        ASSERT_TRUE(astra_rclcpp_test::SpinUntil(
            executor, [&attempts] { return attempts.load() >= 2; }, std::chrono::milliseconds(3000)));
        EXPECT_GE(executor.exception_count(), 2U) << "a throwing callback is reported and the timer keeps its period";
    }

    TEST_F(TimerTest, APeriodMustBePositiveAndTheCallbackPresent)
    {
        auto node = Node::make_shared("invalid_timer", "/test", context_);
        EXPECT_THROW(node->create_timer(std::chrono::nanoseconds(0), [] {}), RCLError);
        EXPECT_THROW(node->create_timer(std::chrono::milliseconds(-1), [] {}), RCLError);
        EXPECT_THROW(node->create_timer(std::chrono::milliseconds(10), nullptr), RCLError);
    }

} // namespace
