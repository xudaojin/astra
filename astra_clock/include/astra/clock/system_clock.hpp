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
#ifndef ASTRA_CLOCK_SYSTEM_CLOCK_HPP_
#define ASTRA_CLOCK_SYSTEM_CLOCK_HPP_

#include "astra/clock/clock.hpp"

namespace astra
{
    namespace clock
    {

        /// Wall clock time backed by CLOCK_REALTIME.
        ///
        /// now() may jump forwards or backwards when the system time is adjusted (NTP,
        /// manual set); is_steady() therefore stays false. sleep_until() re-reads the
        /// clock after every early wake-up, so an adjustment during a wait lengthens or
        /// shortens the remaining sleep instead of being ignored.
        ///
        /// Errors (clock_gettime()/nanosleep() failure) are reported as
        /// std::runtime_error carrying the module prefix "astra_clock:".
        class SystemClock final : public Clock
        {
        public:
            SystemClock() = default;
            ~SystemClock() override = default;

            SystemClock(const SystemClock&) = delete;
            SystemClock& operator=(const SystemClock&) = delete;

            ClockType type() const override { return ClockType::kSystem; }

            Time now() const override;

            void sleep_for(Duration duration) override;

            void sleep_until(Time time_point) override;
        };

    } // namespace clock
} // namespace astra

#endif // ASTRA_CLOCK_SYSTEM_CLOCK_HPP_
