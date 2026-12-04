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

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <thread>
#include <vector>

#include "astra/clock/simulation_clock.hpp"

namespace
{

    using astra::clock::ClockEvent;
    using astra::clock::ClockType;
    using astra::clock::Duration;
    using astra::clock::JumpHandler;
    using astra::clock::SimulationClock;
    using astra::clock::Time;
    using astra::clock::TimeJump;

    constexpr int64_t kNanosecondsPerMillisecond = 1000000;
    /// A target no test reaches accidentally.
    constexpr int64_t kUnreachableTime = 1000000000000000000;

    /// Polls @p flag for at most 5 s, so a lost wake-up fails the test instead of
    /// hanging it.
    bool wait_for_flag(const std::atomic<bool>& flag)
    {
        for (int i = 0; i < 5000; ++i)
        {
            if (flag.load())
            {
                return true;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return flag.load();
    }

} // namespace

TEST(SimulationClockTest, NowFollowsSetTime)
{
    SimulationClock clock;
    EXPECT_EQ(0, clock.now().nanoseconds());

    clock.set_time(Time::from_seconds(1.5));
    EXPECT_EQ(1500000000, clock.now().nanoseconds());

    clock.set_time(Time::from_nanoseconds(-250));
    EXPECT_EQ(-250, clock.now().nanoseconds());
}

TEST(SimulationClockTest, TypeAndSteadiness)
{
    SimulationClock clock;
    EXPECT_EQ(ClockType::kSimulation, clock.type());
    EXPECT_FALSE(clock.is_steady());
}

TEST(SimulationClockTest, ForwardJumpIsReported)
{
    SimulationClock clock;
    std::vector<TimeJump> jumps;
    JumpHandler handler;
    handler.pre_callback = [&jumps](const TimeJump& jump) { jumps.push_back(jump); };
    clock.add_jump_handler(handler);

    clock.set_time(Time::from_nanoseconds(500));

    ASSERT_EQ(1u, jumps.size());
    EXPECT_EQ(ClockType::kSimulation, jumps[0].clock_type);
    EXPECT_EQ(0, jumps[0].before.nanoseconds());
    EXPECT_EQ(500, jumps[0].after.nanoseconds());
    EXPECT_TRUE(jumps[0].is_forward);
}

TEST(SimulationClockTest, BackwardJumpIsReported)
{
    SimulationClock clock;
    std::vector<TimeJump> jumps;
    JumpHandler handler;
    handler.pre_callback = [&jumps](const TimeJump& jump) { jumps.push_back(jump); };
    clock.add_jump_handler(handler);
    clock.set_time(Time::from_nanoseconds(500));
    jumps.clear();

    clock.set_time(Time::from_nanoseconds(100));

    ASSERT_EQ(1u, jumps.size());
    EXPECT_EQ(500, jumps[0].before.nanoseconds());
    EXPECT_EQ(100, jumps[0].after.nanoseconds());
    EXPECT_FALSE(jumps[0].is_forward);
    EXPECT_EQ(100, clock.now().nanoseconds());
}

TEST(SimulationClockTest, NoEventWhenTimeDoesNotChange)
{
    SimulationClock clock;
    int calls = 0;
    JumpHandler handler;
    handler.pre_callback = [&calls](const TimeJump&) { ++calls; };
    handler.post_callback = [&calls](const TimeJump&) { ++calls; };
    clock.add_jump_handler(handler);

    clock.set_time(Time::from_nanoseconds(42));
    clock.set_time(Time::from_nanoseconds(42));

    EXPECT_EQ(2, calls);
}

TEST(SimulationClockTest, ThresholdSuppressesSmallJumps)
{
    SimulationClock clock;
    int calls = 0;
    JumpHandler handler;
    handler.threshold = Duration::from_nanoseconds(1000);
    handler.pre_callback = [&calls](const TimeJump&) { ++calls; };
    clock.add_jump_handler(handler);

    clock.set_time(Time::from_nanoseconds(500));
    EXPECT_EQ(0, calls);
    clock.set_time(Time::from_nanoseconds(1200));
    EXPECT_EQ(0, calls);

    clock.set_time(Time::from_nanoseconds(2200));
    EXPECT_EQ(1, calls);
    clock.set_time(Time::from_nanoseconds(1000));
    EXPECT_EQ(2, calls);
}

TEST(SimulationClockTest, RemovedHandlerIsNotCalled)
{
    SimulationClock clock;
    int calls = 0;
    JumpHandler handler;
    handler.pre_callback = [&calls](const TimeJump&) { ++calls; };
    const ClockEvent::HandlerId id = clock.add_jump_handler(handler);
    EXPECT_TRUE(clock.remove_jump_handler(id));
    EXPECT_FALSE(clock.remove_jump_handler(id));

    clock.set_time(Time::from_nanoseconds(10));

    EXPECT_EQ(0, calls);
}

TEST(SimulationClockTest, RemoveInsideCallbackDoesNotDeadlock)
{
    SimulationClock clock;
    int pre_calls = 0;
    int post_calls = 0;
    ClockEvent::HandlerId id = 0;
    JumpHandler handler;
    handler.pre_callback = [&clock, &id, &pre_calls](const TimeJump&)
    {
        ++pre_calls;
        EXPECT_TRUE(clock.remove_jump_handler(id));
    };
    handler.post_callback = [&post_calls](const TimeJump&) { ++post_calls; };
    id = clock.add_jump_handler(handler);

    EXPECT_NO_THROW(clock.set_time(Time::from_nanoseconds(10)));
    EXPECT_EQ(1, pre_calls);
    EXPECT_EQ(1, post_calls);

    EXPECT_NO_THROW(clock.set_time(Time::from_nanoseconds(20)));
    EXPECT_EQ(1, pre_calls);
    EXPECT_EQ(1, post_calls);
}

TEST(SimulationClockTest, ThrowingHandlerDoesNotEscapeSetTime)
{
    SimulationClock clock;
    JumpHandler handler;
    handler.pre_callback = [](const TimeJump&) { throw std::runtime_error("handler failed"); };
    handler.post_callback = [](const TimeJump&) { throw 7; };
    clock.add_jump_handler(handler);

    EXPECT_NO_THROW(clock.set_time(Time::from_nanoseconds(100)));
    EXPECT_EQ(2u, clock.failed_callback_count());
    EXPECT_EQ(100, clock.now().nanoseconds());
}

TEST(SimulationClockTest, NonPositiveSleepReturnsImmediately)
{
    SimulationClock clock;
    clock.sleep_for(Duration());
    clock.sleep_for(Duration::from_seconds(-1));
    clock.sleep_until(Time());
    clock.sleep_until(Time::from_nanoseconds(-1000));

    EXPECT_EQ(0, clock.now().nanoseconds());
}

TEST(SimulationClockTest, SleepForCompletesWhenTimeAdvances)
{
    auto clock = std::make_shared<SimulationClock>();
    std::atomic<bool> completed{false};
    std::thread sleeper(
        [clock, &completed]()
        {
            clock->sleep_for(Duration::from_nanoseconds(10 * kNanosecondsPerMillisecond));
            completed = true;
        });

    // Advance the simulated time in 20 ms steps until the sleeper returns; this
    // is race free regardless of when the sleeper actually blocks.
    for (int i = 0; i < 1000 && !completed.load(); ++i)
    {
        clock->set_time(clock->now() + Duration::from_nanoseconds(20 * kNanosecondsPerMillisecond));
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    EXPECT_TRUE(wait_for_flag(completed));
    if (completed.load())
    {
        sleeper.join();
    }
    else
    {
        sleeper.detach();
    }
}

TEST(SimulationClockTest, SleepUntilCompletesWhenTargetIsReached)
{
    auto clock = std::make_shared<SimulationClock>();
    std::atomic<bool> completed{false};
    std::thread sleeper(
        [clock, &completed]()
        {
            clock->sleep_until(Time::from_nanoseconds(50 * kNanosecondsPerMillisecond));
            completed = true;
        });

    for (int i = 1; i <= 1000 && !completed.load(); ++i)
    {
        clock->set_time(Time::from_nanoseconds(static_cast<int64_t>(i) * 10 * kNanosecondsPerMillisecond));
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    EXPECT_TRUE(wait_for_flag(completed));
    if (completed.load())
    {
        sleeper.join();
    }
    else
    {
        sleeper.detach();
    }
}

TEST(SimulationClockTest, SleepStaysBlockedWithoutAdvance)
{
    auto clock = std::make_shared<SimulationClock>();
    std::atomic<bool> completed{false};
    std::thread sleeper(
        [clock, &completed]()
        {
            clock->sleep_until(Time::from_nanoseconds(kUnreachableTime));
            completed = true;
        });

    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    EXPECT_FALSE(completed.load());

    clock->set_time(Time::from_nanoseconds(kUnreachableTime));
    EXPECT_TRUE(wait_for_flag(completed));
    if (completed.load())
    {
        sleeper.join();
    }
    else
    {
        sleeper.detach();
    }
}

TEST(SimulationClockTest, ShutdownReleasesBlockedSleep)
{
    auto clock = std::make_shared<SimulationClock>();
    std::atomic<bool> completed{false};
    std::thread sleeper(
        [clock, &completed]()
        {
            clock->sleep_until(Time::from_nanoseconds(kUnreachableTime));
            completed = true;
        });

    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    EXPECT_FALSE(completed.load());

    clock->shutdown();
    EXPECT_TRUE(wait_for_flag(completed));
    if (completed.load())
    {
        sleeper.join();
    }
    else
    {
        sleeper.detach();
    }
}

TEST(SimulationClockTest, SleepReturnsImmediatelyAfterShutdown)
{
    SimulationClock clock;
    clock.shutdown();
    clock.shutdown();

    const auto started = std::chrono::steady_clock::now();
    clock.sleep_for(Duration::from_seconds(10));
    clock.sleep_until(Time::from_seconds(10));
    const auto elapsed = std::chrono::steady_clock::now() - started;

    EXPECT_LT(elapsed, std::chrono::seconds(1));
}

TEST(SimulationClockTest, ConcurrentSetTimeAndNow)
{
    auto clock = std::make_shared<SimulationClock>();
    constexpr int kWriterThreads = 4;
    constexpr int kReaderThreads = 4;
    constexpr int kIterations = 20000;
    std::atomic<int> finished{0};
    std::vector<std::thread> threads;
    threads.reserve(kWriterThreads + kReaderThreads);

    for (int writer = 0; writer < kWriterThreads; ++writer)
    {
        threads.emplace_back(
            [clock, writer, &finished]()
            {
                for (int step = 0; step < kIterations; ++step)
                {
                    clock->set_time(Time::from_nanoseconds(static_cast<int64_t>(writer) * 1000000 + step));
                }
                ++finished;
            });
    }
    for (int reader = 0; reader < kReaderThreads; ++reader)
    {
        threads.emplace_back(
            [clock, &finished]()
            {
                int64_t observed = 0;
                for (int step = 0; step < kIterations; ++step)
                {
                    observed = clock->now().nanoseconds();
                }
                EXPECT_GE(observed, 0);
                ++finished;
            });
    }

    // The whole batch must finish within 5 s; a deadlock is reported, not waited on.
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (finished.load() < kWriterThreads + kReaderThreads && std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    const int completed = finished.load();
    EXPECT_EQ(kWriterThreads + kReaderThreads, completed);
    if (completed == kWriterThreads + kReaderThreads)
    {
        for (std::thread& thread : threads)
        {
            thread.join();
        }
    }
    else
    {
        for (std::thread& thread : threads)
        {
            thread.detach();
        }
    }
}
