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
#ifndef ASTRA_RCLCPP_TIMER_HPP_
#define ASTRA_RCLCPP_TIMER_HPP_

/// Timer: a periodic callback on an explicit clock (`docs/design/astra_rclcpp.md`
/// §3.4).

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>

#include "astra/clock/clock.hpp"
#include "astra/rcl/timer.hpp"
#include "astra/rclcpp/callback_group.hpp"
#include "astra/rclcpp/detail/node_impl.hpp"
#include "astra/rclcpp/exceptions.hpp"

namespace astra
{
    namespace rclcpp
    {

        /// A period and the callback the executor runs every time it elapses.
        ///
        /// The deadline arithmetic lives in astra_rcl (astra_rcl_timer_t): a late call
        /// re-arms at now + period, so a stalled executor never produces a burst of
        /// catch-up callbacks. This class adds what the user model needs: cancel/reset,
        /// a callback group and a concrete clock.
        ///
        /// Clock: the default is the steady clock, so a wall clock adjustment cannot
        /// fire or delay a period. A simulation clock can be injected
        /// (Node::create_timer(..., clock)); the executor then re-evaluates the deadline
        /// at least every 20 ms, so a frozen simulation clock costs latency instead of
        /// hanging (§4.5).
        ///
        /// Thread safety: cancel()/reset()/is_canceled() may be called from any thread,
        /// including from another callback of the same executor. The callback itself
        /// runs on the executor thread and is never run concurrently with itself.
        class Timer final
        {
        public:
            using SharedPtr = std::shared_ptr<Timer>;
            using Callback = std::function<void()>;

            ~Timer();

            Timer(const Timer&) = delete;
            Timer& operator=(const Timer&) = delete;

            const std::shared_ptr<CallbackGroup>& callback_group() const noexcept { return group_; }

            /// The node state behind this timer, so it outlives the Node object.
            const std::shared_ptr<detail::NodeImpl>& node_impl() const noexcept { return node_; }

            std::chrono::nanoseconds period() const noexcept { return period_; }

            /// Stop firing. Returns false when the timer was already canceled.
            ///
            /// A canceled timer stays usable: reset() re-arms it.
            bool cancel();

            /// Re-arm at now + period, discarding the current deadline.
            ///
            /// Returns false when the timer is finished (the node is gone).
            bool reset();

            bool is_canceled() const;

            /// True when the current time passed the deadline. Reads the clock only.
            bool is_ready() const;

            /// Nanoseconds until the deadline, -1 when there is none.
            std::int64_t time_until_next() const;

            /// True when the clock is steady (a period cannot be delayed by a clock jump).
            bool uses_steady_clock() const noexcept { return clock_ && clock_->is_steady(); }

            /// A stable description for diagnostics, for example "timer(/vehicle/state: 20ms)".
            const std::string& description() const noexcept { return description_; }

            // --- internal to the executors -------------------------------------------
            /// Claim one due period. False when the timer is not due or already claimed,
            /// so two executor threads never run the same period twice.
            bool claim_due();

            /// Run the user callback and re-arm. A throwing callback is re-thrown after
            /// the timer was re-armed, so the executor reports it without losing the timer.
            void execute();

            std::mutex& execution_mutex() noexcept { return execution_mutex_; }

        private:
            friend class Node;

            Timer(std::shared_ptr<detail::NodeImpl> node, std::shared_ptr<clock::Clock> clock,
                  std::chrono::nanoseconds period, Callback callback, std::shared_ptr<CallbackGroup> group);

            /// Create the astra_rcl timer (or recreate it after a cancel).
            void StartLocked();

            void Rearm();

            std::shared_ptr<detail::NodeImpl> node_;
            std::shared_ptr<clock::Clock> clock_;
            Callback callback_;
            std::shared_ptr<CallbackGroup> group_;
            astra_rcl_timer_t handle_{};
            astra_rcl_clock_t rcl_clock_{};
            std::chrono::nanoseconds period_;
            std::string description_;
            mutable std::mutex mutex_;
            std::mutex execution_mutex_;
            bool canceled_{true};
            bool claimed_{false};
        };

    } // namespace rclcpp
} // namespace astra

#endif // ASTRA_RCLCPP_TIMER_HPP_
