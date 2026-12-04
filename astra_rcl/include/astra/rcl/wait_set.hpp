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
#ifndef ASTRA_RCL_WAIT_SET_HPP_
#define ASTRA_RCL_WAIT_SET_HPP_

/// A blocking wait over a fixed set of subscriptions and guard conditions
/// (docs/design/astra_rcl.md §3.9).

#include "astra/rcl/guard_condition.hpp"
#include "astra/rcl/subscription.hpp"
#include "astra/rcl/types.hpp"

#ifdef __cplusplus
extern "C" {
#endif

/// The runtime handle; treat @c impl as private. A zero-initialized handle is
/// the "not initialized" value.
struct astra_rcl_wait_set_t
{
    void* impl;
};
typedef struct astra_rcl_wait_set_t astra_rcl_wait_set_t;

/// Create a wait set in @p context that can hold at most @p max_subscriptions
/// subscriptions and @p max_guard_conditions guard conditions.
///
/// The context is a required parameter, not a convenience: the middleware wait set
/// is created from the context's participant at init, so a wait set that watches
/// only guard conditions is fully usable (no subscription needed to "establish" it)
/// and every entity added later must come from the same context
/// (docs/design/astra_rcl.md §4.3).
///
/// The counts are caps, not reservations: an add beyond the cap fails with
/// ASTRA_RCL_RET_INVALID_ARGUMENT instead of growing the set, so the storage bound
/// of an executor loop is fixed at init.
///
/// Errors: ASTRA_RCL_RET_INVALID_ARGUMENT (null @p wait_set or @p context, or both
/// caps 0), ASTRA_RCL_RET_NOT_INITIALIZED (@p context is not initialized or already
/// shut down), ASTRA_RCL_RET_ALREADY_INITIALIZED, ASTRA_RCL_RET_BAD_ALLOC,
/// ASTRA_RCL_RET_ERROR (the backend refused to create the wait set).
ASTRA_RCL_EXPORT astra_rcl_ret_t astra_rcl_wait_set_init(astra_rcl_wait_set_t* wait_set,
                                                         const astra_rcl_context_t* context, size_t max_subscriptions,
                                                         size_t max_guard_conditions);

/// Forget every entity added so far. Idempotent.
///
/// Errors: ASTRA_RCL_RET_INVALID_ARGUMENT (null handle),
/// ASTRA_RCL_RET_NOT_INITIALIZED, ASTRA_RCL_RET_ERROR (the underlying wait set
/// could not be recreated because the context is gone).
ASTRA_RCL_EXPORT astra_rcl_ret_t astra_rcl_wait_set_clear(astra_rcl_wait_set_t* wait_set);

/// Watch @p subscription; it makes astra_rcl_wait() return once it has a sample
/// to take.
///
/// The subscription must belong to the context of the wait set; an entity of
/// another context is ASTRA_RCL_RET_INVALID_ARGUMENT.
///
/// @param added  set to true when the subscription was registered and to false in
///               every other case (including every failure).
///
/// Errors: ASTRA_RCL_RET_INVALID_ARGUMENT (null @p subscription or @p added, the
/// cap is reached, the entity belongs to another context),
/// ASTRA_RCL_RET_NOT_INITIALIZED (the wait set or its context is finished),
/// ASTRA_RCL_RET_ALREADY_EXISTS (already added), ASTRA_RCL_RET_ERROR.
ASTRA_RCL_EXPORT astra_rcl_ret_t astra_rcl_wait_set_add_subscription(astra_rcl_wait_set_t* wait_set,
                                                                     const astra_rcl_subscription_t* subscription,
                                                                     bool* added);

/// Watch @p guard_condition; it makes astra_rcl_wait() return while it holds a
/// trigger. A wait set that watches only guard conditions is supported: the
/// context given to init is what the middleware wake source is created from.
/// @p added follows astra_rcl_wait_set_add_subscription().
///
/// Errors: as astra_rcl_wait_set_add_subscription().
ASTRA_RCL_EXPORT astra_rcl_ret_t astra_rcl_wait_set_add_guard_condition(
    astra_rcl_wait_set_t* wait_set, const astra_rcl_guard_condition_t* guard_condition, bool* added);

/// Block until at least one watched entity is ready or @p timeout_ns expires.
///
/// @param timeout_ns    nanoseconds to wait; a negative value waits until
///                      something is ready, 0 polls once without blocking.
/// @param ready_count   receives the number of ready entities; 0 on a timeout.
///                      Must not be null.
///
/// Return values:
///  - ASTRA_RCL_RET_OK: something is ready (*@p ready_count > 0).
///  - ASTRA_RCL_RET_TIMEOUT: the deadline expired, *@p ready_count is 0. A normal
///    outcome, not a failure, but the error state is left unset.
///  - ASTRA_RCL_RET_NOT_INITIALIZED: the wait set or the context is gone.
///  - ASTRA_RCL_RET_INVALID_ARGUMENT: null @p ready_count, or an infinite timeout
///    on a wait set with no entity (it could never return).
///  - ASTRA_RCL_RET_INVALID_STATE: called from the thread that is already inside
///    astra_rcl_wait() on the same wait set.
///
/// Postcondition: the pending triggers of the guard conditions registered here
/// are consumed (docs/design/astra_rcl.md §4.4), so a guard wakes exactly one
/// wait per trigger.
ASTRA_RCL_EXPORT astra_rcl_ret_t astra_rcl_wait(astra_rcl_wait_set_t* wait_set, int64_t timeout_ns,
                                                size_t* ready_count);

/// Finish the wait set. The watched entities are not touched and stay usable.
/// Idempotent.
///
/// Called while another thread is inside astra_rcl_wait() it blocks until that
/// wait returns (the wait set is not destroyed under a waiter); plan the shutdown
/// of a blocking wait with a guard condition, not with fini.
///
/// Errors: ASTRA_RCL_RET_INVALID_ARGUMENT (null @p wait_set).
ASTRA_RCL_EXPORT astra_rcl_ret_t astra_rcl_wait_set_fini(astra_rcl_wait_set_t* wait_set);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* ASTRA_RCL_WAIT_SET_HPP_ */