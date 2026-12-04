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
#include "astra/clock/steady_clock.hpp"

#include "astra/clock/detail/posix_clock.hpp"

namespace astra
{
    namespace clock
    {

        Time SteadyClock::now() const { return Time::from_nanoseconds(internal::steady_time_now()); }

        void SteadyClock::sleep_for(Duration duration)
        {
            internal::sleep_for(internal::steady_time_now, "CLOCK_MONOTONIC", duration.nanoseconds());
        }

        void SteadyClock::sleep_until(Time time_point)
        {
            internal::sleep_until(internal::steady_time_now, "CLOCK_MONOTONIC", time_point.nanoseconds());
        }

    } // namespace clock
} // namespace astra
