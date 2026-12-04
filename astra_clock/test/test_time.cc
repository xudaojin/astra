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
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>

#include "astra/clock/time.hpp"

namespace
{

    using astra::clock::Duration;
    using astra::clock::Time;

    constexpr int64_t kInt64Max = std::numeric_limits<int64_t>::max();
    constexpr int64_t kInt64Min = std::numeric_limits<int64_t>::min();

} // namespace

TEST(DurationTest, FactoriesAndAccessors)
{
    EXPECT_EQ(0, Duration().nanoseconds());
    EXPECT_EQ(1500000000, Duration::from_nanoseconds(1500000000).nanoseconds());
    EXPECT_DOUBLE_EQ(1.5, Duration::from_seconds(1.5).seconds());
    EXPECT_EQ(1500000000, Duration::from_seconds(1.5).nanoseconds());
    EXPECT_EQ(-250000000, Duration::from_seconds(-0.25).nanoseconds());
    EXPECT_EQ(2500000000, Duration::from_seconds(2, 500000000u).nanoseconds());
    EXPECT_EQ(-750000000, Duration::from_seconds(-1, 250000000u).nanoseconds());
    EXPECT_EQ(kInt64Max, Duration::from_nanoseconds(kInt64Max).nanoseconds());
}

TEST(DurationTest, ChronoRoundtrip)
{
    const Duration duration = Duration::from_nanoseconds(1234567);
    EXPECT_EQ(1234567, duration.to_chrono().count());
    EXPECT_EQ(duration, Duration::from_chrono(duration.to_chrono()));
    EXPECT_EQ(2000000000, Duration::from_chrono(std::chrono::seconds(2)).nanoseconds());
    EXPECT_EQ(1500000, Duration::from_chrono(std::chrono::microseconds(1500)).nanoseconds());
}

TEST(DurationTest, ArithmeticOperators)
{
    const Duration one_second = Duration::from_seconds(1);
    const Duration half_second = Duration::from_seconds(0.5);
    EXPECT_EQ(Duration::from_seconds(1.5), one_second + half_second);
    EXPECT_EQ(Duration::from_seconds(0.5), one_second - half_second);
    EXPECT_EQ(Duration::from_seconds(-0.5), half_second - one_second);
    EXPECT_EQ(Duration::from_seconds(3), one_second * 3);
    EXPECT_EQ(Duration::from_seconds(3), 3 * one_second);
    EXPECT_EQ(Duration::from_seconds(-2), one_second * -2);
}

TEST(DurationTest, Comparisons)
{
    const Duration small = Duration::from_nanoseconds(1);
    const Duration large = Duration::from_nanoseconds(2);
    EXPECT_TRUE(small == Duration::from_nanoseconds(1));
    EXPECT_TRUE(small != large);
    EXPECT_TRUE(small < large);
    EXPECT_TRUE(small <= large);
    EXPECT_TRUE(small <= Duration::from_nanoseconds(1));
    EXPECT_FALSE(small > large);
    EXPECT_TRUE(large > small);
    EXPECT_TRUE(large >= small);
    EXPECT_FALSE(large < small);
}

TEST(DurationTest, OverflowThrows)
{
    EXPECT_THROW(Duration::from_nanoseconds(kInt64Max) + Duration::from_nanoseconds(1), std::overflow_error);
    EXPECT_THROW(Duration::from_nanoseconds(kInt64Min) - Duration::from_nanoseconds(1), std::overflow_error);
    EXPECT_THROW(Duration::from_nanoseconds(kInt64Max) * 2, std::overflow_error);
    EXPECT_THROW(Duration::from_nanoseconds(kInt64Min) * 2, std::overflow_error);
    EXPECT_THROW(Duration::from_seconds(1e300), std::overflow_error);
    EXPECT_THROW(Duration::from_seconds(9223372037.0), std::overflow_error);
    EXPECT_THROW(Duration::from_seconds(kInt64Max, 0), std::overflow_error);
    EXPECT_THROW(Duration::from_seconds(std::numeric_limits<double>::infinity()), std::invalid_argument);
    EXPECT_THROW(Duration::from_seconds(std::nan("")), std::invalid_argument);
    EXPECT_THROW(Duration::from_seconds(0, 1000000000u), std::invalid_argument);
}

TEST(TimeTest, FactoriesAndAccessors)
{
    EXPECT_EQ(0, Time().nanoseconds());
    EXPECT_EQ(-1000, Time::from_nanoseconds(-1000).nanoseconds());
    EXPECT_DOUBLE_EQ(-0.000001, Time::from_nanoseconds(-1000).seconds());
    EXPECT_EQ(2000000000, Time::from_seconds(2).nanoseconds());
    EXPECT_EQ(-750000000, Time::from_seconds(-1, 250000000u).nanoseconds());
}

TEST(TimeTest, ChronoRoundtrip)
{
    const Time time = Time::from_nanoseconds(-42);
    EXPECT_EQ(-42, time.to_chrono().count());
    EXPECT_EQ(time, Time::from_chrono(time.to_chrono()));
    EXPECT_EQ(3000000000, Time::from_chrono(std::chrono::seconds(3)).nanoseconds());
}

TEST(TimeTest, DurationRoundtrip)
{
    const Time start = Time::from_seconds(-1.5);
    const Duration offsets[] = {Duration::from_nanoseconds(0), Duration::from_seconds(1.5),
                                Duration::from_seconds(-2.25), Duration::from_nanoseconds(7)};
    for (const Duration& offset : offsets)
    {
        const Time shifted = start + offset;
        EXPECT_EQ(offset, shifted - start);
        EXPECT_EQ(start, shifted - offset);
    }
}

TEST(TimeTest, Comparisons)
{
    const Time early = Time::from_nanoseconds(-5);
    const Time late = Time::from_nanoseconds(5);
    EXPECT_TRUE(early == Time::from_nanoseconds(-5));
    EXPECT_TRUE(early != late);
    EXPECT_TRUE(early < late);
    EXPECT_TRUE(early <= late);
    EXPECT_TRUE(early <= Time::from_nanoseconds(-5));
    EXPECT_TRUE(late > early);
    EXPECT_TRUE(late >= early);
    EXPECT_FALSE(late < early);
    EXPECT_LT(early, Time() + Duration::from_nanoseconds(1));
}

TEST(TimeTest, OverflowThrows)
{
    EXPECT_THROW(Time::from_nanoseconds(kInt64Max) + Duration::from_nanoseconds(1), std::overflow_error);
    EXPECT_THROW(Time::from_nanoseconds(kInt64Min) - Duration::from_nanoseconds(1), std::overflow_error);
    EXPECT_THROW(Time::from_nanoseconds(kInt64Max) - Time::from_nanoseconds(kInt64Min), std::overflow_error);
    EXPECT_THROW(Time::from_seconds(9223372037.0), std::overflow_error);
    EXPECT_EQ(1, (Time::from_nanoseconds(kInt64Max) - Time::from_nanoseconds(kInt64Max - 1)).nanoseconds());
}
