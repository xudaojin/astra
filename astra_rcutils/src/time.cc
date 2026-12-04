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
#include "astra/rcutils/time.hpp"

#include <cerrno>
#include <cstdint>
#include <cstring>
#include <ctime>

#include "astra/rcutils/error_handling.hpp"

namespace
{

    constexpr int64_t kNanosecondsPerSecond = 1000000000;

    astra_rcutils_ret_t read_clock(clockid_t clock_id, const char* clock_name, const char* function_name,
                                   astra_rcutils_time_point_value_t* now)
    {
        struct timespec timestamp;
        if (::clock_gettime(clock_id, &timestamp) != 0)
        {
            const int saved_errno = errno;
            ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_ERROR,
                                               "astra_rcutils_%s: clock_gettime(%s) failed: %s", function_name,
                                               clock_name, std::strerror(saved_errno));
        }
        if (static_cast<int64_t>(timestamp.tv_sec) > INT64_MAX / kNanosecondsPerSecond ||
            static_cast<int64_t>(timestamp.tv_sec) < INT64_MIN / kNanosecondsPerSecond)
        {
            ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_ERROR,
                                               "astra_rcutils_%s: clock value is outside the int64 nanosecond range",
                                               function_name);
        }
        *now = static_cast<int64_t>(timestamp.tv_sec) * kNanosecondsPerSecond + static_cast<int64_t>(timestamp.tv_nsec);
        return ASTRA_RCUTILS_RET_OK;
    }

} // namespace

extern "C" {

astra_rcutils_ret_t astra_rcutils_system_time_now(astra_rcutils_time_point_value_t* now)
{
    if (now == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_NULL_ARGUMENT,
                                           "astra_rcutils_system_time_now: 'now' must not be null");
    }
    return read_clock(CLOCK_REALTIME, "CLOCK_REALTIME", "system_time_now", now);
}

astra_rcutils_ret_t astra_rcutils_steady_time_now(astra_rcutils_time_point_value_t* now)
{
    if (now == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_NULL_ARGUMENT,
                                           "astra_rcutils_steady_time_now: 'now' must not be null");
    }
    return read_clock(CLOCK_MONOTONIC, "CLOCK_MONOTONIC", "steady_time_now", now);
}

astra_rcutils_ret_t astra_rcutils_nanoseconds_to_seconds(int64_t nanoseconds, int32_t* seconds,
                                                         uint32_t* nanoseconds_part)
{
    if (seconds == nullptr || nanoseconds_part == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_NULL_ARGUMENT,
                                           "astra_rcutils_nanoseconds_to_seconds: output pointers must not be null");
    }
    int64_t seconds_value = nanoseconds / kNanosecondsPerSecond;
    int64_t nanoseconds_value = nanoseconds % kNanosecondsPerSecond;
    if (nanoseconds_value < 0)
    {
        nanoseconds_value += kNanosecondsPerSecond;
        seconds_value -= 1;
    }
    if (seconds_value < INT32_MIN || seconds_value > INT32_MAX)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_INVALID_ARGUMENT,
                                           "astra_rcutils_nanoseconds_to_seconds: %lld ns cannot be represented as "
                                           "int32 seconds",
                                           static_cast<long long>(nanoseconds));
    }
    *seconds = static_cast<int32_t>(seconds_value);
    *nanoseconds_part = static_cast<uint32_t>(nanoseconds_value);
    return ASTRA_RCUTILS_RET_OK;
}

astra_rcutils_ret_t astra_rcutils_seconds_to_nanoseconds(int32_t seconds, uint32_t nanoseconds,
                                                         int64_t* nanoseconds_out)
{
    if (nanoseconds_out == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_NULL_ARGUMENT,
                                           "astra_rcutils_seconds_to_nanoseconds: 'nanoseconds_out' must not be null");
    }
    if (nanoseconds >= static_cast<uint32_t>(kNanosecondsPerSecond))
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_INVALID_ARGUMENT,
                                           "astra_rcutils_seconds_to_nanoseconds: nanoseconds (%u) must be less than "
                                           "1000000000",
                                           nanoseconds);
    }
    const int64_t max_seconds = INT64_MAX / kNanosecondsPerSecond;
    if (static_cast<int64_t>(seconds) > max_seconds)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_INVALID_ARGUMENT,
                                           "astra_rcutils_seconds_to_nanoseconds: seconds (%d) exceeds the int64 "
                                           "nanosecond range",
                                           seconds);
    }
    *nanoseconds_out = static_cast<int64_t>(seconds) * kNanosecondsPerSecond + static_cast<int64_t>(nanoseconds);
    return ASTRA_RCUTILS_RET_OK;
}

} // extern "C"
