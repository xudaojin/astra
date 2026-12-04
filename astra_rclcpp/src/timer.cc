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
#include "astra/rclcpp/timer.hpp"

#include <exception>
#include <string>
#include <utility>

#include "astra/logging/alog.hpp"
#include "astra/rcl/errors.hpp"

namespace astra
{
    namespace rclcpp
    {
        namespace
        {

            /// Reads the astra::clock::Clock behind an astra_rcl_clock_t.
            int64_t ClockNowNs(void* user_data)
            {
                auto* clock = static_cast<clock::Clock*>(user_data);
                if (clock == nullptr)
                {
                    return -1;
                }
                try
                {
                    return clock->now().nanoseconds();
                }
                catch (...)
                {
                    return -1;
                }
            }

            /// astra_rcl requires a non-null timer callback; the executor decides when the
            /// user callback runs, so the one rcl sees does nothing. It is what re-arms the
            /// deadline inside astra_rcl_timer_call().
            void IgnoreTimerCallback(void*) {}

        } // namespace

        Timer::Timer(std::shared_ptr<detail::NodeImpl> node, std::shared_ptr<clock::Clock> clock,
                     std::chrono::nanoseconds period, Callback callback, std::shared_ptr<CallbackGroup> group) :
            node_(std::move(node)), clock_(std::move(clock)), callback_(std::move(callback)), group_(std::move(group)),
            period_(period)
        {
            if (!callback_)
            {
                throw RCLError(ASTRA_RCL_RET_INVALID_ARGUMENT, "create_timer: the callback is empty");
            }
            if (!clock_)
            {
                throw RCLError(ASTRA_RCL_RET_INVALID_ARGUMENT, "create_timer: the clock is null");
            }
            if (period_.count() <= 0)
            {
                throw RCLError(ASTRA_RCL_RET_INVALID_ARGUMENT,
                               "create_timer: the period must be positive, got " + std::to_string(period_.count()) +
                                   "ns");
            }
            description_ = "timer(" + node_->name() + ": " + std::to_string(period_.count()) + "ns)";
            rcl_clock_.now_ns = &ClockNowNs;
            rcl_clock_.user_data = clock_.get();
            const std::lock_guard<std::mutex> lock(mutex_);
            StartLocked();
        }

        Timer::~Timer()
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            if (!canceled_)
            {
                static_cast<void>(astra_rcl_timer_fini(&handle_));
                canceled_ = true;
            }
        }

        void Timer::StartLocked()
        {
            const astra_rcl_ret_t initialized =
                astra_rcl_timer_init(&handle_, &rcl_clock_, period_.count(), &IgnoreTimerCallback, nullptr);
            if (initialized != ASTRA_RCL_RET_OK)
            {
                throw_rcl_error(initialized, "create_timer " + description_);
            }
            canceled_ = false;
            claimed_ = false;
        }

        bool Timer::cancel()
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            if (canceled_)
            {
                return false;
            }
            static_cast<void>(astra_rcl_timer_fini(&handle_));
            canceled_ = true;
            claimed_ = false;
            return true;
        }

        bool Timer::reset()
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            claimed_ = false;
            if (canceled_)
            {
                StartLocked();
                return true;
            }
            return astra_rcl_timer_reset(&handle_) == ASTRA_RCL_RET_OK;
        }

        bool Timer::is_canceled() const
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            return canceled_;
        }

        bool Timer::is_ready() const
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            return !canceled_ && astra_rcl_timer_is_ready(&handle_);
        }

        std::int64_t Timer::time_until_next() const
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            if (canceled_)
            {
                return -1;
            }
            return astra_rcl_timer_time_until_next(&handle_);
        }

        bool Timer::claim_due()
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            if (canceled_ || claimed_)
            {
                return false;
            }
            if (!astra_rcl_timer_is_ready(&handle_))
            {
                return false;
            }
            claimed_ = true;
            return true;
        }

        void Timer::execute()
        {
            std::exception_ptr failure;
            try
            {
                callback_();
            }
            catch (...)
            {
                failure = std::current_exception();
            }
            {
                const std::lock_guard<std::mutex> lock(mutex_);
                claimed_ = false;
                if (!canceled_)
                {
                    // Arms now + period (ROS 2 semantics): a stalled executor never produces a
                    // burst of catch-up callbacks.
                    const astra_rcl_ret_t rearmed = astra_rcl_timer_call(&handle_);
                    if (rearmed != ASTRA_RCL_RET_OK)
                    {
                        ALOGW << "astra_rclcpp: " << description_
                              << " could not re-arm: " << astra_rcl_ret_to_string(rearmed) << " ("
                              << last_error_message() << ")";
                    }
                }
            }
            if (failure)
            {
                std::rethrow_exception(failure);
            }
        }

    } // namespace rclcpp
} // namespace astra
