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
#include "astra/clock/simulation_clock.hpp"

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <utility>

namespace astra
{
    namespace clock
    {

        SimulationClock::~SimulationClock() { shutdown(); }

        Time SimulationClock::now() const
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            return Time::from_nanoseconds(nanoseconds_since_epoch_);
        }

        void SimulationClock::sleep_for(Duration duration)
        {
            if (duration.nanoseconds() <= 0)
            {
                return;
            }
            // Reuses Time's overflow check: a deadline past INT64_MAX throws
            // std::overflow_error instead of wrapping into the past.
            sleep_until(now() + duration);
        }

        void SimulationClock::sleep_until(Time time_point)
        {
            std::unique_lock<std::mutex> lock(mutex_);
            condition_.wait(lock, [this, time_point]()
                            { return shutdown_ || nanoseconds_since_epoch_ >= time_point.nanoseconds(); });
        }

        void SimulationClock::set_time(Time time_point)
        {
            Time before;
            {
                const std::lock_guard<std::mutex> lock(mutex_);
                before = Time::from_nanoseconds(nanoseconds_since_epoch_);
                nanoseconds_since_epoch_ = time_point.nanoseconds();
            }
            // Wake and notify outside the lock: sleepers and jump handlers must never be
            // called with the internal state mutex held.
            condition_.notify_all();
            if (time_point != before)
            {
                event_.trigger(TimeJump{ClockType::kSimulation, before, time_point, time_point > before});
            }
        }

        ClockEvent::HandlerId SimulationClock::add_jump_handler(JumpHandler handler)
        {
            return event_.add_jump_handler(std::move(handler));
        }

        bool SimulationClock::remove_jump_handler(ClockEvent::HandlerId id) { return event_.remove_jump_handler(id); }

        std::size_t SimulationClock::failed_callback_count() const noexcept { return event_.failed_callback_count(); }

        void SimulationClock::shutdown()
        {
            {
                const std::lock_guard<std::mutex> lock(mutex_);
                shutdown_ = true;
            }
            condition_.notify_all();
        }

    } // namespace clock
} // namespace astra
