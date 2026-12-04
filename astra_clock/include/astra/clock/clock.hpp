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
#ifndef ASTRA_CLOCK_CLOCK_HPP_
#define ASTRA_CLOCK_CLOCK_HPP_

#include "astra/clock/clock_type.hpp"
#include "astra/clock/time.hpp"

namespace astra
{
    namespace clock
    {

        /// The time abstraction every upper layer programs against.
        ///
        /// A Clock answers "what time is it" (now()) and "wait until" (sleep_for() /
        /// sleep_until()); it never owns timers or executors, which belong to
        /// astra_rcl / astra_rclcpp.
        ///
        /// Thread safety: implementations must allow now() and the sleep functions to
        /// be called from any thread concurrently with the time being advanced. The
        /// base class itself has no state.
        class Clock
        {
        public:
            /// A time abstraction is used through a Clock*; the vtable is the ABI.
            virtual ~Clock() = default;

            /// The kind of time this clock reports.
            virtual ClockType type() const = 0;

            /// The current time. Whether the value can decrease depends on the clock:
            /// only a clock whose is_steady() is true never jumps backwards.
            virtual Time now() const = 0;

            /// Block until the clock has advanced by at least @p duration. A
            /// non-positive duration returns immediately.
            virtual void sleep_for(Duration duration) = 0;

            /// Block until the clock has reached @p time_point. A time point at or before
            /// now() returns immediately.
            virtual void sleep_until(Time time_point) = 0;

            /// True when the clock never jumps (kSteady). False for kSystem and
            /// kSimulation, so callers measuring elapsed time use the steady clock.
            virtual bool is_steady() const { return false; }
        };

    } // namespace clock
} // namespace astra

#endif // ASTRA_CLOCK_CLOCK_HPP_
