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
#include <ctime>

#include "astra/rcutils/error_handling.hpp"
#include "astra/rcutils/time.hpp"

namespace
{

    constexpr int64_t kNanosecondsPerSecond = 1000000000;

} // namespace

TEST(TimeTest, SystemTimeMatchesWallClock)
{
    astra_rcutils_time_point_value_t now = 0;
    ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_system_time_now(&now));
    const int64_t wall_clock = static_cast<int64_t>(std::time(nullptr)) * kNanosecondsPerSecond;
    const int64_t difference = (now > wall_clock) ? (now - wall_clock) : (wall_clock - now);
    EXPECT_LT(difference, static_cast<int64_t>(60) * kNanosecondsPerSecond);
}

TEST(TimeTest, SteadyTimeIsMonotonic)
{
    astra_rcutils_time_point_value_t previous = 0;
    ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_steady_time_now(&previous));
    for (int i = 0; i < 10000; ++i)
    {
        astra_rcutils_time_point_value_t current = 0;
        ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_steady_time_now(&current));
        EXPECT_GE(current, previous);
        previous = current;
    }
}

TEST(TimeTest, SecondsNanosecondsRoundtrip)
{
    struct Case
    {
        int64_t nanoseconds;
        int32_t seconds;
        uint32_t remainder;
    };
    const Case cases[] = {
        {0, 0, 0},
        {1, 0, 1},
        {kNanosecondsPerSecond - 1, 0, 999999999},
        {kNanosecondsPerSecond, 1, 0},
        {-1, -1, 999999999},
        {-kNanosecondsPerSecond, -1, 0},
        {static_cast<int64_t>(INT32_MAX) * kNanosecondsPerSecond, INT32_MAX, 0},
        {static_cast<int64_t>(INT32_MIN) * kNanosecondsPerSecond, INT32_MIN, 0},
    };
    for (const Case& test_case : cases)
    {
        int32_t seconds = 0;
        uint32_t remainder = 0;
        ASSERT_EQ(ASTRA_RCUTILS_RET_OK,
                  astra_rcutils_nanoseconds_to_seconds(test_case.nanoseconds, &seconds, &remainder));
        EXPECT_EQ(test_case.seconds, seconds);
        EXPECT_EQ(test_case.remainder, remainder);

        int64_t roundtrip = 0;
        ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_seconds_to_nanoseconds(seconds, remainder, &roundtrip));
        EXPECT_EQ(test_case.nanoseconds, roundtrip);
    }
}

TEST(TimeTest, OverflowIsRejected)
{
    int32_t seconds = 0;
    uint32_t remainder = 0;
    astra_rcutils_reset_error_state();
    EXPECT_EQ(ASTRA_RCUTILS_RET_INVALID_ARGUMENT,
              astra_rcutils_nanoseconds_to_seconds(INT64_MAX, &seconds, &remainder));
    EXPECT_NE(nullptr, astra_rcutils_get_error_state()->message);
    const int64_t too_large = (static_cast<int64_t>(INT32_MAX) + 1) * kNanosecondsPerSecond;
    EXPECT_EQ(ASTRA_RCUTILS_RET_INVALID_ARGUMENT,
              astra_rcutils_nanoseconds_to_seconds(too_large, &seconds, &remainder));

    int64_t nanoseconds = 0;
    EXPECT_EQ(ASTRA_RCUTILS_RET_INVALID_ARGUMENT, astra_rcutils_seconds_to_nanoseconds(0, 1000000000u, &nanoseconds));

    EXPECT_EQ(ASTRA_RCUTILS_RET_NULL_ARGUMENT, astra_rcutils_system_time_now(nullptr));
    EXPECT_EQ(ASTRA_RCUTILS_RET_NULL_ARGUMENT, astra_rcutils_steady_time_now(nullptr));
    EXPECT_EQ(ASTRA_RCUTILS_RET_NULL_ARGUMENT, astra_rcutils_nanoseconds_to_seconds(0, nullptr, &remainder));
    EXPECT_EQ(ASTRA_RCUTILS_RET_NULL_ARGUMENT, astra_rcutils_seconds_to_nanoseconds(0, 0, nullptr));
}
