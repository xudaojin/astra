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
#ifndef ASTRA_CLOCK_SIMULATION_CLOCK_HPP_
#define ASTRA_CLOCK_SIMULATION_CLOCK_HPP_

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>

#include "astra/clock/clock.hpp"
#include "astra/clock/clock_event.hpp"

namespace astra
{
    namespace clock
    {

        /// A clock whose time only moves when set_time() is called.
        ///
        /// Time starts at 0 and is never derived from the wall clock, so a test can
        /// reproduce a scenario deterministically. now() and set_time() may be called
        /// from any thread; now() takes the internal mutex exactly once and does no
        /// allocation.
        ///
        /// sleep_for()/sleep_until() block on a condition variable and are released by
        /// set_time() reaching their target or by shutdown(). They never fall back to a
        /// wall clock sleep: if nothing advances the simulation they block forever,
        /// which is the intended behaviour of a stalled simulation (see
        /// docs/design/astra_clock.md §5). shutdown() also makes every later sleep
        /// return immediately.
        class SimulationClock final : public Clock
        {
        public:
            SimulationClock() = default;
            /// Releases every thread blocked in a sleep function.
            ~SimulationClock() override;

            SimulationClock(const SimulationClock&) = delete;
            SimulationClock& operator=(const SimulationClock&) = delete;

            ClockType type() const override { return ClockType::kSimulation; }

            Time now() const override;

            void sleep_for(Duration duration) override;

            void sleep_until(Time time_point) override;

            bool is_steady() const override { return false; }

            /// Publish a new simulated time. Thread safe; wakes every sleeper whose target
            /// the new time has reached and reports a jump to the registered handlers.
            /// After shutdown() the value is still updated but nothing is woken.
            void set_time(Time time_point);

            /// Register a jump observer; the id is valid until remove_jump_handler().
            ClockEvent::HandlerId add_jump_handler(JumpHandler handler);

            /// Unregister a jump observer; false when the id is unknown.
            bool remove_jump_handler(ClockEvent::HandlerId id);

            /// Number of jump callbacks that threw and were swallowed.
            std::size_t failed_callback_count() const noexcept;

            /// Release every blocked sleep_for()/sleep_until(); later sleep calls return
            /// immediately. Idempotent, and also performed by the destructor.
            void shutdown();

        private:
            mutable std::mutex mutex_;
            std::condition_variable condition_;
            int64_t nanoseconds_since_epoch_ = 0;
            bool shutdown_ = false;
            ClockEvent event_;
        };

    } // namespace clock
} // namespace astra

#endif // ASTRA_CLOCK_SIMULATION_CLOCK_HPP_
