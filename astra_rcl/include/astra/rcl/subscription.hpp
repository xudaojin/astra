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
#ifndef ASTRA_RCL_SUBSCRIPTION_HPP_
#define ASTRA_RCL_SUBSCRIPTION_HPP_

/// A typed reader on one topic (docs/design/astra_rcl.md §3.7).

#include "astra/rcl/node.hpp"
#include "astra/rcl/type_support.hpp"
#include "astra/rcl/types.hpp"

#ifdef __cplusplus
extern "C" {
#endif

/// The runtime handle; treat @c impl as private. A zero-initialized handle is
/// the "not initialized" value.
struct astra_rcl_subscription_t
{
    void* impl;
};
typedef struct astra_rcl_subscription_t astra_rcl_subscription_t;

/// Create a subscription on @p topic_name in @p node.
///
/// @param capacity how many samples the backend may buffer before dropping the
///                 oldest; must be at least 1 (docs/design/astra_rcl.md §5.4).
///
/// Everything else follows astra_rcl_publisher_init(); the reader half of the QoS
/// is what the backend matches the writer against, so it is never replaced by a
/// backend default.
///
/// Errors: ASTRA_RCL_RET_INVALID_ARGUMENT (null handle/node/type_support, invalid
/// type_support description, empty or over-long topic, invalid QoS, capacity 0),
/// ASTRA_RCL_RET_NOT_INITIALIZED, ASTRA_RCL_RET_ALREADY_INITIALIZED,
/// ASTRA_RCL_RET_QOS_INCOMPATIBLE, ASTRA_RCL_RET_ALREADY_EXISTS,
/// ASTRA_RCL_RET_BAD_ALLOC, ASTRA_RCL_RET_ERROR.
ASTRA_RCL_EXPORT astra_rcl_ret_t astra_rcl_subscription_init(astra_rcl_subscription_t* subscription,
                                                             const astra_rcl_node_t* node,
                                                             const astra_rcl_message_type_support_t* type_support,
                                                             const char* topic_name, const astra_rcl_qos_t* qos,
                                                             size_t capacity);

/// Take the oldest buffered sample into @p message without blocking.
///
/// Type guard (docs/02-wire-protocol.md §3): a sample whose type_name or
/// schema_hash differs from the subscription's type support is dropped and
/// reported as ASTRA_RCL_RET_MESSAGE_TYPE_MISMATCH with @p taken set to false,
/// so no foreign bytes ever reach the deserializer. A conforming backend already
/// drops such samples; this check is the rcl half of the same contract and also
/// covers a backend that hands the sample over.
///
/// @param taken  set to true when a sample was deserialized into @p message and
///               to false in every other case (empty queue, mismatch, failure).
/// @param message untouched unless *@p taken is true.
///
/// Errors: ASTRA_RCL_RET_INVALID_ARGUMENT (null @p message or @p taken),
/// ASTRA_RCL_RET_NOT_INITIALIZED, ASTRA_RCL_RET_MESSAGE_TYPE_MISMATCH,
/// ASTRA_RCL_RET_DESERIALIZE_FAILED, ASTRA_RCL_RET_ERROR.
/// An empty queue is ASTRA_RCL_RET_OK with *@p taken == false.
ASTRA_RCL_EXPORT astra_rcl_ret_t astra_rcl_take(astra_rcl_subscription_t* subscription, void* message, bool* taken);

/// Finish the subscription and release the underlying reader. Idempotent; a
/// subscription already finished by astra_rcl_node_fini() is a no-op.
///
/// A subscription that is still registered in a wait set unregisters itself
/// there, so the wait set keeps working (docs/design/astra_rcl.md §5.2).
///
/// Errors: ASTRA_RCL_RET_INVALID_ARGUMENT (null @p subscription).
ASTRA_RCL_EXPORT astra_rcl_ret_t astra_rcl_subscription_fini(astra_rcl_subscription_t* subscription);

/// The topic name normalized to a leading '/'; null when @p subscription is not
/// initialized.
ASTRA_RCL_EXPORT const char* astra_rcl_subscription_get_topic_name(const astra_rcl_subscription_t* subscription);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* ASTRA_RCL_SUBSCRIPTION_HPP_ */
