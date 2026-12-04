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
#include "astra/rcl/detail/state.hpp"

#include <cstdint>
#include <memory>

#include "astra/clock/steady_clock.hpp"

namespace astra
{
    namespace rcl
    {
        namespace
        {

            /// The clock rcl uses when the caller supplies none.
            ///
            /// This is the only place where astra_rcl reads time on its own, and it reads a
            /// monotonic clock on purpose: a timer measures a *period*, so a wall clock jump
            /// must not make it fire early or never (docs/design/astra_rcl.md §2.3).
            std::int64_t SteadyNowNs(void* user_data)
            {
                static_cast<void>(user_data);
                static const ::astra::clock::SteadyClock clock;
                return clock.now().nanoseconds();
            }

        } // namespace

        TimerState::TimerState(astra_rcl_clock_ns_fn now_ns, void* clock_user_data, std::int64_t period_ns,
                               astra_rcl_timer_callback_t callback, void* user_data) :
            now_ns_(now_ns == nullptr ? &SteadyNowNs : now_ns), clock_user_data_(clock_user_data),
            period_ns_(period_ns), callback_(callback), user_data_(user_data)
        {
            std::int64_t now = 0;
            if (Now(&now))
            {
                last_call_ns_ = now;
                next_call_ns_ = now + period_ns_;
            }
        }

        TimerState::~TimerState() { static_cast<void>(Close()); }

        bool TimerState::Now(std::int64_t* now) const
        {
            if (now_ns_ == nullptr)
            {
                return false;
            }
            *now = now_ns_(clock_user_data_);
            return true;
        }

        bool TimerState::is_ready() const
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!alive_)
            {
                return false;
            }
            std::int64_t now = 0;
            if (!Now(&now))
            {
                return false;
            }
            return now >= next_call_ns_;
        }

        std::int64_t TimerState::time_until_next() const
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!alive_)
            {
                return -1;
            }
            std::int64_t now = 0;
            if (!Now(&now))
            {
                return -1;
            }
            const std::int64_t remaining = next_call_ns_ - now;
            return remaining > 0 ? remaining : 0;
        }

        astra_rcl_ret_t TimerState::Call()
        {
            astra_rcl_timer_callback_t callback = nullptr;
            void* user_data = nullptr;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                if (!alive_)
                {
                    return SetErrorf(ASTRA_RCL_RET_NOT_INITIALIZED, "timer_call: the timer is finished");
                }
                if (callback_ == nullptr)
                {
                    return SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                     "timer_call: the timer was created without a callback");
                }
                std::int64_t now = 0;
                if (!Now(&now))
                {
                    return SetErrorf(ASTRA_RCL_RET_ERROR, "timer_call: the clock source returned no time");
                }
                if (now < next_call_ns_)
                {
                    // An early call is a no-op: the deadline and the callback stay untouched.
                    return ASTRA_RCL_RET_OK;
                }
                callback = callback_;
                user_data = user_data_;
                last_call_ns_ = now;
                // ROS 2 semantics: the next deadline is one period from *now*, so a late call
                // does not produce a burst of catch-up callbacks.
                next_call_ns_ = now + period_ns_;
            }
            // The callback runs without the timer lock, so it may query or reset the timer.
            callback(user_data);
            return ASTRA_RCL_RET_OK;
        }

        astra_rcl_ret_t TimerState::Reset()
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!alive_)
            {
                return SetErrorf(ASTRA_RCL_RET_NOT_INITIALIZED, "timer_reset: the timer is finished");
            }
            std::int64_t now = 0;
            if (!Now(&now))
            {
                return SetErrorf(ASTRA_RCL_RET_ERROR, "timer_reset: the clock source returned no time");
            }
            last_call_ns_ = now;
            next_call_ns_ = now + period_ns_;
            return ASTRA_RCL_RET_OK;
        }

        astra_rcl_ret_t TimerState::Close()
        {
            std::lock_guard<std::mutex> lock(mutex_);
            alive_ = false;
            callback_ = nullptr;
            return ASTRA_RCL_RET_OK;
        }

    } // namespace rcl
} // namespace astra

extern "C" {

astra_rcl_ret_t astra_rcl_timer_init(astra_rcl_timer_t* timer, const astra_rcl_clock_t* clock, int64_t period_ns,
                                     astra_rcl_timer_callback_t callback, void* user_data)
{
    return astra::rcl::Guarded(
        "timer_init",
        [&]() -> astra_rcl_ret_t
        {
            if (timer == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "timer_init: timer is null");
            }
            if (timer->impl != nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_ALREADY_INITIALIZED,
                                             "timer_init: the timer is already initialized");
            }
            if (period_ns <= 0)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                             "timer_init: period_ns must be positive (got %lld)",
                                             static_cast<long long>(period_ns));
            }
            if (callback == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                             "timer_init: callback is null, so the timer could never fire");
            }
            if (clock != nullptr && clock->now_ns == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                             "timer_init: the clock has no now_ns function");
            }
            auto state = std::make_unique<astra::rcl::TimerState>(clock == nullptr ? nullptr : clock->now_ns,
                                                                  clock == nullptr ? nullptr : clock->user_data,
                                                                  period_ns, callback, user_data);
            timer->impl = state.release();
            return ASTRA_RCL_RET_OK;
        });
}

bool astra_rcl_timer_is_ready(const astra_rcl_timer_t* timer)
{
    return astra::rcl::GuardedBool("timer_is_ready",
                                   [&]()
                                   {
                                       auto* state = timer == nullptr
                                           ? nullptr
                                           : astra::rcl::StateOf<astra::rcl::TimerState>(timer->impl);
                                       return state != nullptr && state->is_ready();
                                   });
}

int64_t astra_rcl_timer_time_until_next(const astra_rcl_timer_t* timer)
{
    return astra::rcl::GuardedValue<std::int64_t>(
        "timer_time_until_next", -1,
        [&]() -> std::int64_t
        {
            auto* state = timer == nullptr ? nullptr : astra::rcl::StateOf<astra::rcl::TimerState>(timer->impl);
            return state != nullptr ? state->time_until_next() : static_cast<std::int64_t>(-1);
        });
}

astra_rcl_ret_t astra_rcl_timer_call(astra_rcl_timer_t* timer)
{
    return astra::rcl::Guarded(
        "timer_call",
        [&]() -> astra_rcl_ret_t
        {
            if (timer == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "timer_call: timer is null");
            }
            auto* state = astra::rcl::StateOf<astra::rcl::TimerState>(timer->impl);
            if (state == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_NOT_INITIALIZED,
                                             "timer_call: the timer is not initialized or already finished");
            }
            return state->Call();
        });
}

astra_rcl_ret_t astra_rcl_timer_reset(astra_rcl_timer_t* timer)
{
    return astra::rcl::Guarded(
        "timer_reset",
        [&]() -> astra_rcl_ret_t
        {
            if (timer == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "timer_reset: timer is null");
            }
            auto* state = astra::rcl::StateOf<astra::rcl::TimerState>(timer->impl);
            if (state == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_NOT_INITIALIZED,
                                             "timer_reset: the timer is not initialized or already finished");
            }
            return state->Reset();
        });
}

astra_rcl_ret_t astra_rcl_timer_fini(astra_rcl_timer_t* timer)
{
    return astra::rcl::Guarded("timer_fini",
                               [&]() -> astra_rcl_ret_t
                               {
                                   if (timer == nullptr)
                                   {
                                       return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                                                    "timer_fini: timer is null");
                                   }
                                   auto* state = astra::rcl::StateOf<astra::rcl::TimerState>(timer->impl);
                                   if (state == nullptr)
                                   {
                                       return ASTRA_RCL_RET_OK;
                                   }
                                   timer->impl = nullptr;
                                   static_cast<void>(state->Close());
                                   state->Release();
                                   return ASTRA_RCL_RET_OK;
                               });
}

} // extern "C"