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
#include "astra/clock/clock_event.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

namespace astra
{
    namespace clock
    {
        namespace
        {

            /// True when @p after differs from @p before by at least @p threshold.
            ///
            /// The distance is computed in the unsigned domain so that a jump between the
            /// two int64 extremes cannot overflow; such a distance always exceeds any
            /// representable threshold, which is exactly the wanted answer.
            bool passes_threshold(const Time& before, const Time& after, const Duration& threshold)
            {
                if (after == before)
                {
                    return false;
                }
                const int64_t threshold_nanoseconds = threshold.nanoseconds();
                if (threshold_nanoseconds <= 0)
                {
                    return true;
                }
                const uint64_t distance = (after > before)
                    ? static_cast<uint64_t>(after.nanoseconds()) - static_cast<uint64_t>(before.nanoseconds())
                    : static_cast<uint64_t>(before.nanoseconds()) - static_cast<uint64_t>(after.nanoseconds());
                return distance >= static_cast<uint64_t>(threshold_nanoseconds);
            }

        } // namespace

        ClockEvent::HandlerId ClockEvent::add_jump_handler(JumpHandler handler)
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            const HandlerId id = next_handler_id_++;
            handlers_.emplace(id, std::move(handler));
            return id;
        }

        bool ClockEvent::remove_jump_handler(HandlerId id)
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            return handlers_.erase(id) > 0;
        }

        void ClockEvent::trigger(const TimeJump& jump)
        {
            // Snapshot under the lock, dispatch without it: a callback may register or
            // remove handlers without deadlocking.
            std::vector<JumpHandler> handlers;
            {
                const std::lock_guard<std::mutex> lock(mutex_);
                handlers.reserve(handlers_.size());
                for (const auto& entry : handlers_)
                {
                    handlers.push_back(entry.second);
                }
            }

            std::vector<const JumpHandler*> selected;
            selected.reserve(handlers.size());
            for (const JumpHandler& handler : handlers)
            {
                if (passes_threshold(jump.before, jump.after, handler.threshold))
                {
                    selected.push_back(&handler);
                }
            }

            const auto invoke = [this, &jump](const std::function<void(const TimeJump&)>& callback)
            {
                if (!callback)
                {
                    return;
                }
                try
                {
                    callback(jump);
                }
                catch (...)
                {
                    failed_callback_count_.fetch_add(1, std::memory_order_relaxed);
                }
            };

            // Two phases across all handlers: every pre_callback first, then every
            // post_callback.
            for (const JumpHandler* handler : selected)
            {
                invoke(handler->pre_callback);
            }
            for (const JumpHandler* handler : selected)
            {
                invoke(handler->post_callback);
            }
        }

        std::size_t ClockEvent::failed_callback_count() const noexcept
        {
            return failed_callback_count_.load(std::memory_order_relaxed);
        }

    } // namespace clock
} // namespace astra
