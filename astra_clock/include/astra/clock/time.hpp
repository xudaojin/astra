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
#ifndef ASTRA_CLOCK_TIME_HPP_
#define ASTRA_CLOCK_TIME_HPP_

#include <chrono>
#include <cstdint>

namespace astra
{
    namespace clock
    {

        /// A signed time interval with nanosecond resolution.
        ///
        /// The value is stored as a single int64 nanosecond count, so the representable
        /// range is about +/-292 years. Operators and factories never wrap: an
        /// operation whose result does not fit throws std::overflow_error, and a
        /// factory given an unrepresentable input (NaN, >= 1e9 nanoseconds) throws
        /// std::invalid_argument.
        class Duration
        {
        public:
            /// A zero duration.
            constexpr Duration() noexcept = default;

            /// Create a duration of @p nanoseconds.
            static constexpr Duration from_nanoseconds(int64_t nanoseconds) noexcept { return Duration(nanoseconds); }

            /// Create a duration of @p seconds rounded to the nearest nanosecond.
            ///
            /// @throws std::invalid_argument when @p seconds is not finite.
            /// @throws std::overflow_error when |seconds| > 9223372036.0 (about 292 years).
            static Duration from_seconds(double seconds);

            /// Create a duration from a (seconds, nanoseconds) pair. The two parts are
            /// added: @p seconds may be negative while @p nanoseconds is always a
            /// non-negative offset, which matches the floor semantics of
            /// astra_rcutils_nanoseconds_to_seconds.
            ///
            /// @throws std::invalid_argument when @p nanoseconds >= 1000000000.
            /// @throws std::overflow_error when the result does not fit in int64 nanoseconds.
            static Duration from_seconds(int64_t seconds, uint32_t nanoseconds);

            /// The duration in nanoseconds.
            constexpr int64_t nanoseconds() const noexcept { return nanoseconds_; }

            /// The duration in seconds.
            constexpr double seconds() const noexcept { return static_cast<double>(nanoseconds_) / 1e9; }

            /// Convert to std::chrono::nanoseconds.
            constexpr std::chrono::nanoseconds to_chrono() const noexcept
            {
                return std::chrono::nanoseconds(nanoseconds_);
            }

            /// Convert from any std::chrono duration that converts exactly to nanoseconds
            /// (nanoseconds, microseconds, milliseconds, seconds, minutes, hours).
            static constexpr Duration from_chrono(std::chrono::nanoseconds value) noexcept
            {
                return Duration(static_cast<int64_t>(value.count()));
            }

        private:
            explicit constexpr Duration(int64_t nanoseconds) noexcept : nanoseconds_(nanoseconds) {}

            int64_t nanoseconds_ = 0;
        };

        /// @throws std::overflow_error when the sum does not fit in int64 nanoseconds.
        Duration operator+(Duration lhs, Duration rhs);

        /// @throws std::overflow_error when the difference does not fit in int64 nanoseconds.
        Duration operator-(Duration lhs, Duration rhs);

        /// @throws std::overflow_error when the product does not fit in int64 nanoseconds.
        Duration operator*(Duration duration, int factor);

        /// @throws std::overflow_error when the product does not fit in int64 nanoseconds.
        Duration operator*(int factor, Duration duration);

        constexpr bool operator==(Duration lhs, Duration rhs) noexcept
        {
            return lhs.nanoseconds() == rhs.nanoseconds();
        }

        constexpr bool operator!=(Duration lhs, Duration rhs) noexcept { return !(lhs == rhs); }

        constexpr bool operator<(Duration lhs, Duration rhs) noexcept { return lhs.nanoseconds() < rhs.nanoseconds(); }

        constexpr bool operator<=(Duration lhs, Duration rhs) noexcept { return !(rhs < lhs); }

        constexpr bool operator>(Duration lhs, Duration rhs) noexcept { return rhs < lhs; }

        constexpr bool operator>=(Duration lhs, Duration rhs) noexcept { return !(lhs < rhs); }

        /// A point in time as a signed nanosecond count.
        ///
        /// A Time may be negative: a SimulationClock starts at 0 and therefore has to
        /// represent instants before its own epoch. The meaning of the epoch depends on
        /// the clock that produced the value (Unix epoch for kSystem, an arbitrary boot
        /// instant for kSteady, the simulation start for kSimulation), so Time values
        /// from different clock types must never be compared or subtracted.
        class Time
        {
        public:
            /// The clock's epoch (nanoseconds = 0).
            constexpr Time() noexcept = default;

            /// Create a time of @p nanoseconds since the clock's epoch.
            static constexpr Time from_nanoseconds(int64_t nanoseconds) noexcept { return Time(nanoseconds); }

            /// Create a time of @p seconds since the clock's epoch, rounded to the nearest
            /// nanosecond.
            ///
            /// @throws std::invalid_argument when @p seconds is not finite.
            /// @throws std::overflow_error when |seconds| > 9223372036.0 (about 292 years).
            static Time from_seconds(double seconds);

            /// Create a time from a (seconds, nanoseconds) pair.
            ///
            /// @throws std::invalid_argument when @p nanoseconds >= 1000000000.
            /// @throws std::overflow_error when the result does not fit in int64 nanoseconds.
            static Time from_seconds(int64_t seconds, uint32_t nanoseconds);

            /// The time in nanoseconds since the clock's epoch.
            constexpr int64_t nanoseconds() const noexcept { return nanoseconds_since_epoch_; }

            /// The time in seconds since the clock's epoch.
            constexpr double seconds() const noexcept { return static_cast<double>(nanoseconds_since_epoch_) / 1e9; }

            /// Convert to std::chrono::nanoseconds since the clock's epoch.
            constexpr std::chrono::nanoseconds to_chrono() const noexcept
            {
                return std::chrono::nanoseconds(nanoseconds_since_epoch_);
            }

            /// Convert from any std::chrono duration that converts exactly to nanoseconds.
            static constexpr Time from_chrono(std::chrono::nanoseconds value) noexcept
            {
                return Time(static_cast<int64_t>(value.count()));
            }

        private:
            explicit constexpr Time(int64_t nanoseconds) noexcept : nanoseconds_since_epoch_(nanoseconds) {}

            int64_t nanoseconds_since_epoch_ = 0;
        };

        /// @throws std::overflow_error when the result does not fit in int64 nanoseconds.
        Time operator+(Time time_point, Duration duration);

        /// @throws std::overflow_error when the result does not fit in int64 nanoseconds.
        Time operator-(Time time_point, Duration duration);

        /// @throws std::overflow_error when the difference does not fit in int64 nanoseconds.
        Duration operator-(Time lhs, Time rhs);

        constexpr bool operator==(Time lhs, Time rhs) noexcept { return lhs.nanoseconds() == rhs.nanoseconds(); }

        constexpr bool operator!=(Time lhs, Time rhs) noexcept { return !(lhs == rhs); }

        constexpr bool operator<(Time lhs, Time rhs) noexcept { return lhs.nanoseconds() < rhs.nanoseconds(); }

        constexpr bool operator<=(Time lhs, Time rhs) noexcept { return !(rhs < lhs); }

        constexpr bool operator>(Time lhs, Time rhs) noexcept { return rhs < lhs; }

        constexpr bool operator>=(Time lhs, Time rhs) noexcept { return !(lhs < rhs); }

    } // namespace clock
} // namespace astra

#endif // ASTRA_CLOCK_TIME_HPP_
