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
#include "astra/clock/time.hpp"

#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <string>

namespace astra
{
    namespace clock
    {
        namespace
        {

            constexpr int64_t kNanosecondsPerSecond = 1000000000;

            // floor(INT64_MAX / 1e9) seconds; the small margin keeps seconds * 1e9 inside
            // the int64 range before the rounding step.
            constexpr double kMaxSeconds = 9223372036.0;

            [[noreturn]] void throw_overflow(const char* operation)
            {
                throw std::overflow_error(std::string("astra_clock: ") + operation +
                                          ": result does not fit in int64 nanoseconds");
            }

            [[noreturn]] void throw_invalid_argument(const char* operation, const char* reason)
            {
                throw std::invalid_argument(std::string("astra_clock: ") + operation + ": " + reason);
            }

            int64_t add_nanoseconds(int64_t lhs, int64_t rhs, const char* operation)
            {
                int64_t result = 0;
                if (__builtin_add_overflow(lhs, rhs, &result))
                {
                    throw_overflow(operation);
                }
                return result;
            }

            int64_t subtract_nanoseconds(int64_t lhs, int64_t rhs, const char* operation)
            {
                int64_t result = 0;
                if (__builtin_sub_overflow(lhs, rhs, &result))
                {
                    throw_overflow(operation);
                }
                return result;
            }

            int64_t multiply_nanoseconds(int64_t value, int factor, const char* operation)
            {
                int64_t result = 0;
                if (__builtin_mul_overflow(value, static_cast<int64_t>(factor), &result))
                {
                    throw_overflow(operation);
                }
                return result;
            }

            int64_t nanoseconds_from_seconds(double seconds, const char* operation)
            {
                if (!std::isfinite(seconds))
                {
                    throw_invalid_argument(operation, "seconds must be finite");
                }
                if (seconds > kMaxSeconds || seconds < -kMaxSeconds)
                {
                    throw_overflow(operation);
                }
                return static_cast<int64_t>(std::llround(seconds * 1e9));
            }

            int64_t nanoseconds_from_parts(int64_t seconds, uint32_t nanoseconds, const char* operation)
            {
                if (nanoseconds >= static_cast<uint32_t>(kNanosecondsPerSecond))
                {
                    throw_invalid_argument(operation, "nanoseconds must be less than 1000000000");
                }
                int64_t base = 0;
                if (__builtin_mul_overflow(seconds, kNanosecondsPerSecond, &base))
                {
                    throw_overflow(operation);
                }
                int64_t total = 0;
                if (__builtin_add_overflow(base, static_cast<int64_t>(nanoseconds), &total))
                {
                    throw_overflow(operation);
                }
                return total;
            }

        } // namespace

        Duration Duration::from_seconds(double seconds)
        {
            return Duration(nanoseconds_from_seconds(seconds, "Duration::from_seconds"));
        }

        Duration Duration::from_seconds(int64_t seconds, uint32_t nanoseconds)
        {
            return Duration(nanoseconds_from_parts(seconds, nanoseconds, "Duration::from_seconds"));
        }

        Duration operator+(Duration lhs, Duration rhs)
        {
            return Duration::from_nanoseconds(
                add_nanoseconds(lhs.nanoseconds(), rhs.nanoseconds(), "Duration::operator+"));
        }

        Duration operator-(Duration lhs, Duration rhs)
        {
            return Duration::from_nanoseconds(
                subtract_nanoseconds(lhs.nanoseconds(), rhs.nanoseconds(), "Duration::operator-"));
        }

        Duration operator*(Duration duration, int factor)
        {
            return Duration::from_nanoseconds(
                multiply_nanoseconds(duration.nanoseconds(), factor, "Duration::operator*"));
        }

        Duration operator*(int factor, Duration duration) { return duration * factor; }

        Time Time::from_seconds(double seconds)
        {
            return Time(nanoseconds_from_seconds(seconds, "Time::from_seconds"));
        }

        Time Time::from_seconds(int64_t seconds, uint32_t nanoseconds)
        {
            return Time(nanoseconds_from_parts(seconds, nanoseconds, "Time::from_seconds"));
        }

        Time operator+(Time time_point, Duration duration)
        {
            return Time::from_nanoseconds(
                add_nanoseconds(time_point.nanoseconds(), duration.nanoseconds(), "Time::operator+(Duration)"));
        }

        Time operator-(Time time_point, Duration duration)
        {
            return Time::from_nanoseconds(
                subtract_nanoseconds(time_point.nanoseconds(), duration.nanoseconds(), "Time::operator-(Duration)"));
        }

        Duration operator-(Time lhs, Time rhs)
        {
            return Duration::from_nanoseconds(
                subtract_nanoseconds(lhs.nanoseconds(), rhs.nanoseconds(), "Time::operator-(Time)"));
        }

    } // namespace clock
} // namespace astra
