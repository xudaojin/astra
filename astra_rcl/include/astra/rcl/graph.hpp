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
 * @date    2026-12-05
 *****************************************************************************/
#ifndef ASTRA_RCL_GRAPH_HPP_
#define ASTRA_RCL_GRAPH_HPP_

/// The discovery graph of the domain behind a context: the topics, their business
/// types, the endpoints that carry them and the participants that exist
/// (docs/design/astra_rcl.md §3.9).
///
/// Every function here is a snapshot of the same DDS builtin view the rmw layer
/// reports: a topic is in the graph while at least one endpoint carries it, and
/// discovery is asynchronous, so a snapshot may lag by a polling interval. A caller
/// that needs a guarantee polls with a deadline instead of assuming one sample is
/// enough (§5.7).
///
/// **Why this lives on the context and not in the tool.** A graph query is answered
/// by the participant of the calling process, and a participant is itself part of
/// the graph. A tool that created its own participant to look at the domain would
/// therefore count itself: an idle tool asking for participants would see two. The
/// query functions below belong to the one participant this context owns, which is
/// the participant the caller's entities use, so what the caller sees is the domain
/// as the runtime sees it.
///
/// Ownership of the result: every out parameter is filled through the allocator the
/// caller passed to its @c init function, and the caller releases it with the
/// matching @c fini function. Nothing is borrowed from the runtime, so a result may
/// outlive the context it was read from.
///
/// Threading: the query functions may be called from any thread, including while
/// application threads keep publishing on entities of the same context.

#include "astra/rcl/context.hpp"
#include "astra/rcl/types.hpp"

#ifdef __cplusplus
extern "C" {
#endif

/// An owned array of NUL terminated C strings.
///
/// Layout and invariants follow astra_rcutils_string_array_t: 0 <= size <= capacity,
/// data[i] is non-null exactly for i < size, and slots in [size, capacity) are null.
/// The array owns every string it holds, and astra_rcl_string_array_fini() releases
/// all of them together with the backing storage.
struct astra_rcl_string_array_t
{
    /// Owned strings; null exactly when capacity is 0.
    char** data;
    /// Number of valid entries.
    size_t size;
    /// Number of allocated slots.
    size_t capacity;
    /// Allocator of @c data and of every string.
    astra_rcl_allocator_t allocator;
};
typedef struct astra_rcl_string_array_t astra_rcl_string_array_t;

/// Initialize @p array to empty; a null @p allocator means the process default.
///
/// Errors: ASTRA_RCL_RET_INVALID_ARGUMENT (null @p array), ASTRA_RCL_RET_INVALID_STATE
/// (the array already holds strings: fini it first, an init over a populated array
/// would leak them).
ASTRA_RCL_EXPORT astra_rcl_ret_t astra_rcl_string_array_init(astra_rcl_string_array_t* array,
                                                             const astra_rcl_allocator_t* allocator);

/// Release every element and the backing storage, then zero the struct. Idempotent:
/// a second call and a call on an all-zero struct are ASTRA_RCL_RET_OK.
///
/// Errors: ASTRA_RCL_RET_INVALID_ARGUMENT (null @p array).
ASTRA_RCL_EXPORT astra_rcl_ret_t astra_rcl_string_array_fini(astra_rcl_string_array_t* array);

/// The topic list of the domain: the name, the business type and the schema hash of
/// every topic that currently has at least one endpoint, the three arrays indexed in
/// lockstep and always of equal size.
///
/// A topic whose endpoints carry no business identity (a peer of another middleware,
/// a hand written DDS writer) is listed with the vendor type name the backend
/// discovered and an empty schema hash; it is never hidden
/// (docs/design/astra_rmw.md §3.11). An empty domain is ASTRA_RCL_RET_OK with empty
/// arrays: for a graph query "nothing there" is an answer, not an error.
struct astra_rcl_topic_names_and_types_t
{
    /// Topic names, for example "/vehicle/state".
    astra_rcl_string_array_t names;
    /// Fully qualified business type per topic; may be empty for a foreign endpoint.
    astra_rcl_string_array_t type_names;
    /// Schema hash per topic, 32 lowercase hex characters, or "" when unknown.
    astra_rcl_string_array_t schema_hashes;
};
typedef struct astra_rcl_topic_names_and_types_t astra_rcl_topic_names_and_types_t;

/// Initialize every array of @p topics to empty (see astra_rcl_string_array_init()).
///
/// Errors: ASTRA_RCL_RET_INVALID_ARGUMENT (null @p topics), ASTRA_RCL_RET_INVALID_STATE
/// (as astra_rcl_string_array_init()).
ASTRA_RCL_EXPORT astra_rcl_ret_t
astra_rcl_topic_names_and_types_init(astra_rcl_topic_names_and_types_t* topics,
                                     const astra_rcl_allocator_t* allocator);

/// Release the three arrays. Idempotent.
///
/// Errors: ASTRA_RCL_RET_INVALID_ARGUMENT (null @p topics).
ASTRA_RCL_EXPORT astra_rcl_ret_t astra_rcl_topic_names_and_types_fini(
    astra_rcl_topic_names_and_types_t* topics);

/// One endpoint (data writer or data reader) of one topic.
struct astra_rcl_endpoint_info_t
{
    /// Opaque, domain unique identity of the endpoint; only equality is defined.
    /// Owned by the array that holds this entry.
    char* guid;
    /// True for a data writer, false for a data reader.
    bool is_publisher;
    /// Business type the endpoint carries, or "" when the backend could not learn it.
    char* type_name;
    /// Schema hash of that type, or "" for an endpoint that published none.
    char* schema_hash;
};
typedef struct astra_rcl_endpoint_info_t astra_rcl_endpoint_info_t;

/// An owned array of endpoint records; every string of every entry belongs to it.
struct astra_rcl_endpoint_info_array_t
{
    /// Owned records; null exactly when @c size is 0.
    astra_rcl_endpoint_info_t* data;
    /// Number of valid entries.
    size_t size;
    /// Allocator of @c data and of every string in it.
    astra_rcl_allocator_t allocator;
};
typedef struct astra_rcl_endpoint_info_array_t astra_rcl_endpoint_info_array_t;

/// Initialize @p endpoints to empty; a null @p allocator means the process default.
///
/// Errors: ASTRA_RCL_RET_INVALID_ARGUMENT (null @p endpoints), ASTRA_RCL_RET_INVALID_STATE
/// (the array already holds records).
ASTRA_RCL_EXPORT astra_rcl_ret_t
astra_rcl_endpoint_info_array_init(astra_rcl_endpoint_info_array_t* endpoints,
                                   const astra_rcl_allocator_t* allocator);

/// Release every record and the backing storage. Idempotent.
///
/// Errors: ASTRA_RCL_RET_INVALID_ARGUMENT (null @p endpoints).
ASTRA_RCL_EXPORT astra_rcl_ret_t
astra_rcl_endpoint_info_array_fini(astra_rcl_endpoint_info_array_t* endpoints);

/// Fill @p topics with the topic list of the domain of @p context.
///
/// Preconditions: @p topics was initialized (or zero-initialized) and is disposed of
/// by astra_rcl_topic_names_and_types_fini(). @p topics is cleared first, so a stale
/// list from an earlier call is never reported.
///
/// Errors: ASTRA_RCL_RET_INVALID_ARGUMENT (null @p context or @p topics),
/// ASTRA_RCL_RET_NOT_INITIALIZED (the context is not initialized or already shut
/// down), ASTRA_RCL_RET_UNSUPPORTED (the backend implements no graph query),
/// ASTRA_RCL_RET_BAD_ALLOC, ASTRA_RCL_RET_ERROR (the backend refused; the error state
/// carries the astra_rmw code and message).
ASTRA_RCL_EXPORT astra_rcl_ret_t
astra_rcl_get_topic_names_and_types(const astra_rcl_context_t* context,
                                    astra_rcl_topic_names_and_types_t* topics);

/// How many writers and readers @p topic has in the domain of @p context.
///
/// The counts include the endpoints of the calling process, deliberately: the graph
/// is the domain, not "everybody but me".
///
/// A topic that is not in the graph reports zero counts and ASTRA_RCL_RET_OK - for a
/// graph query "nothing there" is an answer, not an error.
///
/// Errors: ASTRA_RCL_RET_INVALID_ARGUMENT (null @p context, null/empty @p topic, null
/// @p publishers or @p subscribers), ASTRA_RCL_RET_NOT_INITIALIZED,
/// ASTRA_RCL_RET_UNSUPPORTED, ASTRA_RCL_RET_ERROR.
ASTRA_RCL_EXPORT astra_rcl_ret_t astra_rcl_count_endpoints(const astra_rcl_context_t* context,
                                                          const char* topic, size_t* publishers,
                                                          size_t* subscribers);

/// Fill @p guids with one entry per participant of the domain of @p context,
/// including the participant of the context itself.
///
/// Only the vendor identity is exposed; node names, pids and hosts belong to the
/// /astra/discovery_info channel of astra_rclcpp, not to this layer
/// (docs/design/astra_rclcpp.md §3.10).
///
/// Preconditions and errors: as astra_rcl_get_topic_names_and_types().
ASTRA_RCL_EXPORT astra_rcl_ret_t astra_rcl_get_participants(const astra_rcl_context_t* context,
                                                            astra_rcl_string_array_t* guids);

/// Fill @p endpoints with one record per writer and reader of @p topic in the domain
/// of @p context, carrying the business type each endpoint published.
///
/// This is the only query that answers "which business type does this topic carry",
/// because on the envelope wire protocol every DDS endpoint has the same vendor type
/// (docs/02-wire-protocol.md §1). A topic with no endpoint yields an empty array and
/// ASTRA_RCL_RET_OK.
///
/// Preconditions: @p endpoints was initialized (or zero-initialized) and is disposed
/// of by astra_rcl_endpoint_info_array_fini(). @p endpoints is cleared first.
///
/// Errors: as astra_rcl_count_endpoints() (with @p endpoints for the out parameter).
ASTRA_RCL_EXPORT astra_rcl_ret_t astra_rcl_get_endpoint_info(const astra_rcl_context_t* context,
                                                             const char* topic,
                                                             astra_rcl_endpoint_info_array_t* endpoints);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* ASTRA_RCL_GRAPH_HPP_ */
