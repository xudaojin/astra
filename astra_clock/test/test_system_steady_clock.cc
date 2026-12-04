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

#include <cstdint>

#include "astra/clock/steady_clock.hpp"
#include "astra/clock/system_clock.hpp"

namespace
{

    using astra::clock::Clock;
    using astra::clock::ClockType;
    using astra::clock::Duration;
    using astra::clock::SteadyClock;
    using astra::clock::SystemClock;
    using astra::clock::Time;

    constexpr int64_t kNanosecondsPerSecond = 1000000000;
    constexpr int64_t kStartOf2024 = 1704067200;
    constexpr int64_t kStartOf2100 = 4102444800;
    constexpr int64_t kTwoMilliseconds = 2000000;

} // namespace

TEST(SystemClockTest, NowIsAfter2024)
{
    SystemClock clock;
    const Time now = clock.now();
    EXPECT_GT(now.nanoseconds(), kStartOf2024 * kNanosecondsPerSecond);
    EXPECT_LT(now.nanoseconds(), kStartOf2100 * kNanosecondsPerSecond);
}

TEST(SystemClockTest, TypeAndSteadiness)
{
    SystemClock clock;
    EXPECT_EQ(ClockType::kSystem, clock.type());
    EXPECT_FALSE(clock.is_steady());
}

TEST(SystemClockTest, SleepForHonorsDuration)
{
    SystemClock clock;
    const Time start = clock.now();
    clock.sleep_for(Duration::from_nanoseconds(kTwoMilliseconds));
    EXPECT_GE((clock.now() - start).nanoseconds(), kTwoMilliseconds);
}

TEST(SystemClockTest, SleepUntilHonorsTarget)
{
    SystemClock clock;
    const Time start = clock.now();
    clock.sleep_until(start + Duration::from_nanoseconds(kTwoMilliseconds));
    EXPECT_GE((clock.now() - start).nanoseconds(), kTwoMilliseconds);
}

TEST(SystemClockTest, NonPositiveSleepReturnsImmediately)
{
    SystemClock clock;
    const Time start = clock.now();
    clock.sleep_for(Duration());
    clock.sleep_for(Duration::from_seconds(-1));
    clock.sleep_until(start - Duration::from_seconds(1));
    EXPECT_LT((clock.now() - start).nanoseconds(), kNanosecondsPerSecond);
}

TEST(SteadyClockTest, NowIsMonotonic)
{
    SteadyClock clock;
    Time previous = clock.now();
    for (int i = 0; i < 10000; ++i)
    {
        const Time current = clock.now();
        EXPECT_GE(current.nanoseconds(), previous.nanoseconds());
        previous = current;
    }
}

TEST(SteadyClockTest, TypeAndSteadiness)
{
    SteadyClock clock;
    EXPECT_EQ(ClockType::kSteady, clock.type());
    EXPECT_TRUE(clock.is_steady());
}

TEST(SteadyClockTest, SleepForHonorsDuration)
{
    SteadyClock clock;
    const Time start = clock.now();
    clock.sleep_for(Duration::from_nanoseconds(kTwoMilliseconds));
    EXPECT_GE((clock.now() - start).nanoseconds(), kTwoMilliseconds);
}

TEST(SteadyClockTest, SleepUntilHonorsTarget)
{
    SteadyClock clock;
    const Time start = clock.now();
    clock.sleep_until(start + Duration::from_nanoseconds(kTwoMilliseconds));
    EXPECT_GE((clock.now() - start).nanoseconds(), kTwoMilliseconds);
}

TEST(ClockTest, BaseClassDispatch)
{
    SteadyClock steady;
    SystemClock system;
    const Clock* steady_base = &steady;
    const Clock* system_base = &system;

    EXPECT_TRUE(steady_base->is_steady());
    EXPECT_FALSE(system_base->is_steady());
    EXPECT_EQ(ClockType::kSteady, steady_base->type());
    EXPECT_EQ(ClockType::kSystem, system_base->type());
    EXPECT_GE(steady_base->now().nanoseconds(), 0);
}
