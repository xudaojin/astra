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
#ifndef ASTRA_RCL_PUBLISHER_HPP_
#define ASTRA_RCL_PUBLISHER_HPP_

/// A typed writer on one topic (docs/design/astra_rcl.md §3.6).

#include "astra/rcl/node.hpp"
#include "astra/rcl/type_support.hpp"
#include "astra/rcl/types.hpp"

#ifdef __cplusplus
extern "C" {
#endif

/// The runtime handle; treat @c impl as private. A zero-initialized handle is
/// the "not initialized" value.
struct astra_rcl_publisher_t
{
    void* impl;
};
typedef struct astra_rcl_publisher_t astra_rcl_publisher_t;

/// Create a publisher on @p topic_name in @p node.
///
/// @param type_support  the C vtable of the message type; copied by value, its
///                      type_name/schema_hash are copied as strings.
/// @param topic_name    user facing name, for example "/vehicle/state"
///                      (docs/02-wire-protocol.md §3). Leading '/' optional,
///                      non-empty, at most 255 bytes.
/// @param qos           null means astra_rcl_qos_default().
///
/// The type identity (type_name + schema_hash) is registered with the backend at
/// creation time, so a publisher and a subscription of the same topic can only
/// match when both sides agree on it.
///
/// Errors: ASTRA_RCL_RET_INVALID_ARGUMENT (null handle/node/type_support, an
/// invalid type_support description, an empty or over-long topic, an invalid
/// QoS), ASTRA_RCL_RET_NOT_INITIALIZED (node finished or context shut down),
/// ASTRA_RCL_RET_ALREADY_INITIALIZED, ASTRA_RCL_RET_QOS_INCOMPATIBLE,
/// ASTRA_RCL_RET_ALREADY_EXISTS, ASTRA_RCL_RET_BAD_ALLOC, ASTRA_RCL_RET_ERROR.
ASTRA_RCL_EXPORT astra_rcl_ret_t astra_rcl_publisher_init(astra_rcl_publisher_t* publisher,
                                                          const astra_rcl_node_t* node,
                                                          const astra_rcl_message_type_support_t* type_support,
                                                          const char* topic_name, const astra_rcl_qos_t* qos);

/// Serialize @p message with the publisher's type support and hand it to the
/// backend.
///
/// Preconditions: @p publisher is initialized, @p message is a message object of
/// the type the publisher was created with (either from create_message() or a
/// caller-owned instance).
/// Postconditions on success: the bytes were handed to the transport; with no
/// matched subscription they are dropped without blocking
/// (docs/design/astra_rcl.md §5.3). The serialized buffer is released before the
/// call returns, so nothing is retained.
///
/// Errors: ASTRA_RCL_RET_INVALID_ARGUMENT (null @p message),
/// ASTRA_RCL_RET_NOT_INITIALIZED, ASTRA_RCL_RET_SERIALIZE_FAILED (nothing was
/// sent), ASTRA_RCL_RET_QOS_INCOMPATIBLE, ASTRA_RCL_RET_ERROR (backend refused
/// the publish; the error state carries the astra_rmw code and message).
ASTRA_RCL_EXPORT astra_rcl_ret_t astra_rcl_publish(astra_rcl_publisher_t* publisher, const void* message);

/// Publish bytes that are already serialized, stamped with the publisher's own type
/// identity.
///
/// The writer side of astra_rcl_take_serialized() (sample.hpp): a caller that owns no
/// compiled message type — a Python binding, a diagnostic tool, a replay file — encodes
/// the payload itself and hands the bytes over. The type guard is not bypassed: the
/// envelope carries the type_name and schema_hash the publisher was created with, so a
/// subscription of another identity drops the sample exactly as it drops a serialized
/// message, and a code path that can call this function can only ever produce bytes of
/// the type its own publisher declares (docs/design/astra_rcl.md §3.6).
///
/// The budget is not checked here beyond the obvious: rcl does not know the type's
/// layout, so the bytes are handed to the transport unchanged. It is the caller's
/// contract to pass a valid encoding of the publisher's type.
///
/// @param bytes  payload, may be null only when @p size is 0 (a valid empty message)
/// @param size   payload length in bytes
///
/// Errors: ASTRA_RCL_RET_INVALID_ARGUMENT (null publisher, or a null @p bytes with a
/// non-zero @p size), ASTRA_RCL_RET_NOT_INITIALIZED, ASTRA_RCL_RET_BAD_ALLOC,
/// ASTRA_RCL_RET_QOS_INCOMPATIBLE, ASTRA_RCL_RET_ERROR (backend refused the publish;
/// the error state carries the astra_rmw code and message). Nothing is sent on any
/// failure.
ASTRA_RCL_EXPORT astra_rcl_ret_t astra_rcl_publish_serialized(astra_rcl_publisher_t* publisher,
                                                             const void* bytes, size_t size);

/// Finish the publisher and release the underlying writer. Idempotent; a
/// publisher already finished by astra_rcl_node_fini() is a no-op.
///
/// Errors: ASTRA_RCL_RET_INVALID_ARGUMENT (null @p publisher).
ASTRA_RCL_EXPORT astra_rcl_ret_t astra_rcl_publisher_fini(astra_rcl_publisher_t* publisher);

/// The topic name normalized to a leading '/'; null when @p publisher is not
/// initialized.
ASTRA_RCL_EXPORT const char* astra_rcl_publisher_get_topic_name(const astra_rcl_publisher_t* publisher);

/// Number of peer subscriptions the middleware currently reports as matched on
/// this topic, 0 when nothing matched.
///
/// This is the remote half of the graph: a same-process (intra-process) direct
/// delivery does not create a middleware subscription, so it is not counted here.
/// A host that wants to know "are there still out-of-process subscribers?" reads
/// exactly this number.
///
/// A snapshot, not a subscription: it is a plain read of the underlying
/// Publisher::MatchedSubscriptions() and never blocks on discovery.
///
/// Returns 0 for a null or uninitialized handle AND sets the calling thread's error
/// state (this is a query, so it has no return code - the same shape as the other
/// getters, which report failure by returning null/0 and filling the error state).
ASTRA_RCL_EXPORT size_t astra_rcl_publisher_get_matched_subscriptions(const astra_rcl_publisher_t* publisher);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* ASTRA_RCL_PUBLISHER_HPP_ */