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
#ifndef ASTRA_RCL_GUARD_CONDITION_HPP_
#define ASTRA_RCL_GUARD_CONDITION_HPP_

/// A manual, thread safe wake source for a wait set
/// (docs/design/astra_rcl.md §3.8).

#include "astra/rcl/types.hpp"

#ifdef __cplusplus
extern "C" {
#endif

/// Notification hook of a guard condition.
///
/// Called on the thread that triggered the guard condition, AFTER the wake has
/// been issued to every wait set watching it, so the wake is never delayed by
/// host code. It is an observer, not the trigger source: astra_rcl_guard_condition
/// _trigger() is what marks the guard ready, and a null hook is the normal case.
/// The hook runs inside the C ABI: it must not throw and must not call back into
/// this guard condition.
typedef void (*astra_rcl_guard_trigger_fn)(void* user_data);

/// The runtime handle; treat @c impl as private. A zero-initialized handle is
/// the "not initialized" value.
struct astra_rcl_guard_condition_t
{
    void* impl;
};
typedef struct astra_rcl_guard_condition_t astra_rcl_guard_condition_t;

/// Create a guard condition.
///
/// The guard condition is not bound to a middleware entity yet: it acquires one
/// the first time astra_rcl_wait_set_add_guard_condition() registers it, and a
/// trigger raised before that is not lost (it is replayed at registration, see
/// docs/design/astra_rcl.md §4.4).
///
/// Errors: ASTRA_RCL_RET_INVALID_ARGUMENT (null @p guard_condition),
/// ASTRA_RCL_RET_ALREADY_INITIALIZED, ASTRA_RCL_RET_BAD_ALLOC.
ASTRA_RCL_EXPORT astra_rcl_ret_t astra_rcl_guard_condition_init(astra_rcl_guard_condition_t* guard_condition,
                                                                astra_rcl_guard_trigger_fn trigger_fn, void* user_data);

/// Mark the guard condition ready and wake every wait set that watches it.
///
/// Never blocks. Triggers are edges, not counters: two triggers before the next
/// astra_rcl_wait() that consumes them are one wake. Safe from any thread,
/// including a signal-driven thread; it must not be called from the
/// @c trigger_fn hook of the same guard condition.
///
/// Errors: ASTRA_RCL_RET_INVALID_ARGUMENT (null handle),
/// ASTRA_RCL_RET_NOT_INITIALIZED (never initialized or finished),
/// ASTRA_RCL_RET_ERROR (the backend refused the trigger, for example because the
/// context was shut down).
ASTRA_RCL_EXPORT astra_rcl_ret_t astra_rcl_guard_condition_trigger(astra_rcl_guard_condition_t* guard_condition);

/// Finish the guard condition and unregister it from every wait set. Idempotent.
///
/// Errors: ASTRA_RCL_RET_INVALID_ARGUMENT (null @p guard_condition).
ASTRA_RCL_EXPORT astra_rcl_ret_t astra_rcl_guard_condition_fini(astra_rcl_guard_condition_t* guard_condition);

/// True when the guard condition holds a trigger that no astra_rcl_wait() has
/// consumed yet. False for a null or finished handle.
ASTRA_RCL_EXPORT bool astra_rcl_guard_condition_is_triggered(const astra_rcl_guard_condition_t* guard_condition);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* ASTRA_RCL_GUARD_CONDITION_HPP_ */
