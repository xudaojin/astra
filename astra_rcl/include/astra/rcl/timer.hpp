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
#ifndef ASTRA_RCL_TIMER_HPP_
#define ASTRA_RCL_TIMER_HPP_

/// A periodic deadline with an explicit clock source
/// (docs/design/astra_rcl.md §3.10).

#include "astra/rcl/types.hpp"

#ifdef __cplusplus
extern "C" {
#endif

/// Reads the current time of a clock, in nanoseconds.
///
/// The epoch is whatever the source defines; only differences are used, so a
/// monotonically increasing source is required (astra::clock::SteadyClock,
/// CLOCK_MONOTONIC, or a simulation clock).
typedef int64_t (*astra_rcl_clock_ns_fn)(void* user_data);

/// A clock as the C ABI sees it: a function pointer plus its state.
///
/// This exists because a C header cannot name astra::clock::Clock. A host that
/// already owns a Clock fills the pair from it (a one line adapter), and rcl
/// only ever calls astra_rcl_clock_ns_fn; rcl never sleeps on a clock and never
/// advances one, that is the executor's job (docs/design/astra_rcl.md §2.3).
struct astra_rcl_clock_t
{
    astra_rcl_clock_ns_fn now_ns;
    void* user_data;
};
typedef struct astra_rcl_clock_t astra_rcl_clock_t;

/// Called by astra_rcl_timer_call() once the deadline has passed. Must not throw
/// and must not call back into the same timer.
typedef void (*astra_rcl_timer_callback_t)(void* user_data);

/// The runtime handle; treat @c impl as private. A zero-initialized handle is
/// the "not initialized" value.
struct astra_rcl_timer_t
{
    void* impl;
};
typedef struct astra_rcl_timer_t astra_rcl_timer_t;

/// Create a timer that is ready @p period_ns after init and after every call().
///
/// @param clock      null selects the built-in steady clock (astra::clock::
///                   SteadyClock). "Now" is read once at init to arm the first
///                   deadline.
/// @param period_ns  strictly positive period; a non-positive value is
///                   ASTRA_RCL_RET_INVALID_ARGUMENT.
/// @param callback   must be non-null; a null callback is
///                   ASTRA_RCL_RET_INVALID_ARGUMENT at init (and again at call).
///
/// Errors: ASTRA_RCL_RET_INVALID_ARGUMENT (null handle, null callback,
/// period_ns <= 0, a clock whose now_ns is null), ASTRA_RCL_RET_ALREADY_INITIALIZED,
/// ASTRA_RCL_RET_BAD_ALLOC, ASTRA_RCL_RET_ERROR (the clock source failed).
ASTRA_RCL_EXPORT astra_rcl_ret_t astra_rcl_timer_init(astra_rcl_timer_t* timer, const astra_rcl_clock_t* clock,
                                                      int64_t period_ns, astra_rcl_timer_callback_t callback,
                                                      void* user_data);

/// True when the current time reached the deadline. Reads the clock source and
/// never blocks.
///
/// Returns false for a null or finished handle and for a clock that fails; the
/// error state then explains why (docs/design/astra_rcl.md §5.3).
ASTRA_RCL_EXPORT bool astra_rcl_timer_is_ready(const astra_rcl_timer_t* timer);

/// Nanoseconds left until the deadline, 0 when it already passed, -1 for a null
/// or finished handle.
ASTRA_RCL_EXPORT int64_t astra_rcl_timer_time_until_next(const astra_rcl_timer_t* timer);

/// Execute one period: when the deadline passed, invoke the callback and arm the
/// next deadline at now + period_ns (ROS 2 semantics, so a late call does not
/// produce a burst of catch-up callbacks). When the deadline has not passed yet
/// the call is a no-op that returns ASTRA_RCL_RET_OK without invoking anything.
///
/// Errors: ASTRA_RCL_RET_INVALID_ARGUMENT (null handle or a timer created
/// without a callback), ASTRA_RCL_RET_NOT_INITIALIZED, ASTRA_RCL_RET_ERROR
/// (the clock source failed).
ASTRA_RCL_EXPORT astra_rcl_ret_t astra_rcl_timer_call(astra_rcl_timer_t* timer);

/// Re-arm the deadline to now + period_ns, discarding the current one. A timer
/// that is ready stops being ready until one full period passed. Idempotent with
/// respect to the period.
///
/// Errors: ASTRA_RCL_RET_INVALID_ARGUMENT (null handle),
/// ASTRA_RCL_RET_NOT_INITIALIZED, ASTRA_RCL_RET_ERROR (the clock source failed).
ASTRA_RCL_EXPORT astra_rcl_ret_t astra_rcl_timer_reset(astra_rcl_timer_t* timer);

/// Finish the timer. Idempotent.
///
/// Errors: ASTRA_RCL_RET_INVALID_ARGUMENT (null @p timer).
ASTRA_RCL_EXPORT astra_rcl_ret_t astra_rcl_timer_fini(astra_rcl_timer_t* timer);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* ASTRA_RCL_TIMER_HPP_ */
