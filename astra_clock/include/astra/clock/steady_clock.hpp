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
#ifndef ASTRA_CLOCK_STEADY_CLOCK_HPP_
#define ASTRA_CLOCK_STEADY_CLOCK_HPP_

#include "astra/clock/clock.hpp"

namespace astra
{
    namespace clock
    {

        /// Monotonic time backed by CLOCK_MONOTONIC.
        ///
        /// now() never decreases (kernel guarantee, not necessarily strictly
        /// increasing), so this is the clock for measuring elapsed time and for
        /// deadlines that must survive a wall clock adjustment. The epoch is an
        /// arbitrary boot instant: values are meaningful only within one process.
        ///
        /// Errors (clock_gettime()/nanosleep() failure) are reported as
        /// std::runtime_error carrying the module prefix "astra_clock:".
        class SteadyClock final : public Clock
        {
        public:
            SteadyClock() = default;
            ~SteadyClock() override = default;

            SteadyClock(const SteadyClock&) = delete;
            SteadyClock& operator=(const SteadyClock&) = delete;

            ClockType type() const override { return ClockType::kSteady; }

            Time now() const override;

            void sleep_for(Duration duration) override;

            void sleep_until(Time time_point) override;

            bool is_steady() const override { return true; }
        };

    } // namespace clock
} // namespace astra

#endif // ASTRA_CLOCK_STEADY_CLOCK_HPP_
