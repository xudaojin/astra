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
#ifndef ASTRA_CLOCK_CLOCK_EVENT_HPP_
#define ASTRA_CLOCK_CLOCK_EVENT_HPP_

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>

#include "astra/clock/clock_type.hpp"
#include "astra/clock/time.hpp"

namespace astra
{
    namespace clock
    {

        /// One observed change of a clock's value.
        struct TimeJump
        {
            /// The clock that jumped.
            ClockType clock_type;
            /// The value before the jump.
            Time before;
            /// The value after the jump; the clock already reports this value when the
            /// handlers run.
            Time after;
            /// True when after > before, false for a backwards jump.
            bool is_forward;
        };

        /// A registered jump observer.
        ///
        /// Threshold semantics: |after - before| < threshold is not a jump. The default
        /// Duration(0) therefore means "every change is a jump"; a negative threshold
        /// behaves like zero, and a change of exactly the threshold is reported.
        struct JumpHandler
        {
            /// Called for every jump that passes the threshold, before any post_callback.
            std::function<void(const TimeJump&)> pre_callback;
            /// Called for every jump that passes the threshold, after all pre_callbacks.
            std::function<void(const TimeJump&)> post_callback;
            /// The smallest change that counts as a jump.
            Duration threshold;
            /// Opaque pointer owned by the registrant; ClockEvent never dereferences it.
            void* user_data = nullptr;
        };

        /// Jump handler registry and dispatcher.
        ///
        /// Registration and dispatch are serialized by an internal mutex, but callbacks
        /// are always invoked outside it: a callback may add or remove handlers (its
        /// own included) without deadlocking. Each dispatch works on a snapshot taken
        /// when trigger() starts, so a handler removed from a pre_callback still
        /// receives the post_callback of that same jump; the removal takes effect for
        /// the next trigger(). A callback that throws is swallowed and counted (see
        /// failed_callback_count()), never propagated to the caller of trigger().
        class ClockEvent
        {
        public:
            /// Identifies a registration for the lifetime of the ClockEvent; 0 is never
            /// returned.
            using HandlerId = std::uint64_t;

            ClockEvent() = default;
            ~ClockEvent() = default;

            ClockEvent(const ClockEvent&) = delete;
            ClockEvent& operator=(const ClockEvent&) = delete;

            /// Register @p handler and return its id.
            HandlerId add_jump_handler(JumpHandler handler);

            /// Unregister the handler with @p id; false when the id is unknown (already
            /// removed or never issued).
            bool remove_jump_handler(HandlerId id);

            /// Dispatch @p jump to every handler whose threshold it passes: first all
            /// pre_callbacks in registration order, then all post_callbacks. A jump whose
            /// before and after are equal is ignored.
            void trigger(const TimeJump& jump);

            /// Number of callbacks that threw and were swallowed since construction.
            std::size_t failed_callback_count() const noexcept;

        private:
            std::mutex mutex_;
            std::map<HandlerId, JumpHandler> handlers_;
            HandlerId next_handler_id_ = 1;
            std::atomic<std::size_t> failed_callback_count_{0};
        };

    } // namespace clock
} // namespace astra

#endif // ASTRA_CLOCK_CLOCK_EVENT_HPP_
