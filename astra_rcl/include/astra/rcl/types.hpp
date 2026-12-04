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
#ifndef ASTRA_RCL_TYPES_HPP_
#define ASTRA_RCL_TYPES_HPP_

/// Value types of the astra_rcl C ABI (docs/design/astra_rcl.md §3.1).
///
/// This header is compiled by C and by C++ consumers alike: it includes no
/// standard C++ header, declares no member of a C++ class and uses only plain
/// scalar fields, so the layout of every struct below is the ABI.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/// Marks a symbol as part of the public C ABI.
///
/// The library is built with a hidden default visibility, so a symbol without
/// this attribute stays inside libastra_rcl.so; every exported name starts with
/// astra_rcl_ (acceptance criterion 4).
#if defined(__GNUC__) || defined(__clang__)
#define ASTRA_RCL_EXPORT __attribute__((visibility("default")))
#else
#define ASTRA_RCL_EXPORT
#endif

#ifdef __cplusplus
extern "C" {
#endif

/// Return code of every fallible function of this module.
///
/// ASTRA_RCL_RET_OK is zero, so a zero-initialized value means success. A
/// non-OK return always sets the calling thread's error state to a message
/// starting with "astra_rcl: " (docs/00-system-architecture.md §5), readable
/// through astra_rcl_get_error_string() or
/// astra_rcutils_get_error_state(). The enumerator values are ABI: append only.
typedef enum astra_rcl_ret_t
{
    ASTRA_RCL_RET_OK = 0,
    /// Failure that has no more specific code; the error state says what failed.
    ASTRA_RCL_RET_ERROR,
    /// A parameter is null, empty or outside its documented range.
    ASTRA_RCL_RET_INVALID_ARGUMENT,
    /// The call is illegal in the current state (for example shutdown_context
    /// while a node is still alive).
    ASTRA_RCL_RET_INVALID_STATE,
    /// The object was never initialized or is already finished.
    ASTRA_RCL_RET_NOT_INITIALIZED,
    /// init was called on an object that is already initialized.
    ASTRA_RCL_RET_ALREADY_INITIALIZED,
    /// A wait expired with nothing ready; not a failure.
    ASTRA_RCL_RET_TIMEOUT,
    /// A received sample carries another type_name/schema_hash than the
    /// subscription expects; it was dropped and no data was returned.
    ASTRA_RCL_RET_MESSAGE_TYPE_MISMATCH,
    /// The requested QoS cannot be satisfied by this middleware.
    ASTRA_RCL_RET_QOS_INCOMPATIBLE,
    /// The message could not be turned into bytes; nothing was sent.
    ASTRA_RCL_RET_SERIALIZE_FAILED,
    /// The received bytes are not a valid encoding of the message type.
    ASTRA_RCL_RET_DESERIALIZE_FAILED,
    /// An allocation failed.
    ASTRA_RCL_RET_BAD_ALLOC,
    /// A named backend or a library file was not found.
    ASTRA_RCL_RET_NOT_FOUND,
    /// The entity is already registered (duplicate add, conflicting backend).
    ASTRA_RCL_RET_ALREADY_EXISTS,
    /// The operation is not supported by this build or this backend.
    ASTRA_RCL_RET_UNSUPPORTED,
    /// Length of the return-code table; never returned.
    ASTRA_RCL_RET_COUNT
} astra_rcl_ret_t;

/// A C allocator: every callback receives the same @c state pointer.
///
/// Field order and meaning are identical to astra_rcutils_allocator_t; the
/// duplication exists because astra_rcutils' headers are C++-only and this one
/// must compile as C. The implementation converts between the two and asserts
/// the identity with static_assert, so the two definitions cannot drift.
struct astra_rcl_allocator_t
{
    void* state;
    void* (*allocate)(void* state, size_t size);
    void (*deallocate)(void* state, void* pointer);
    void* (*reallocate)(void* state, void* pointer, size_t size);
    void* (*zero_allocate)(void* state, size_t number_of_elements, size_t size_of_element);
};
typedef struct astra_rcl_allocator_t astra_rcl_allocator_t;

/// Return an allocator whose callbacks and state are all null.
ASTRA_RCL_EXPORT astra_rcl_allocator_t astra_rcl_get_zero_initialized_allocator(void);

/// Return a copy of the process-wide default allocator (malloc/free/realloc/calloc).
ASTRA_RCL_EXPORT astra_rcl_allocator_t astra_rcl_get_default_allocator(void);

/// True when all four callbacks are non-null; null is false.
ASTRA_RCL_EXPORT bool astra_rcl_allocator_is_valid(const astra_rcl_allocator_t* allocator);

/// A serialized message as it crosses the C ABI.
///
/// @c buffer holds @c size bytes (which may be zero) and @c capacity is the
/// number of bytes actually allocated for it, so a consumer can reuse the buffer
/// for a later, larger serialization. A zero-initialized value is the canonical
/// "empty" message; astra_rcl_serialized_message_fini() releases it through
/// @c allocator and is idempotent.
struct astra_rcl_serialized_message_t
{
    uint8_t* buffer;
    size_t size;
    size_t capacity;
    astra_rcl_allocator_t allocator;
};
typedef struct astra_rcl_serialized_message_t astra_rcl_serialized_message_t;

enum astra_rcl_qos_history_t
{
    /// Keep the newest @c depth samples, dropping the oldest.
    ASTRA_RCL_QOS_HISTORY_KEEP_LAST = 0,
    /// Keep every sample, bounded by the backend resource limits.
    ASTRA_RCL_QOS_HISTORY_KEEP_ALL
};
typedef enum astra_rcl_qos_history_t astra_rcl_qos_history_t;

enum astra_rcl_qos_reliability_t
{
    ASTRA_RCL_QOS_RELIABILITY_RELIABLE = 0,
    ASTRA_RCL_QOS_RELIABILITY_BEST_EFFORT
};
typedef enum astra_rcl_qos_reliability_t astra_rcl_qos_reliability_t;

enum astra_rcl_qos_durability_t
{
    ASTRA_RCL_QOS_DURABILITY_VOLATILE = 0,
    /// Late joining readers receive samples published before they matched.
    ASTRA_RCL_QOS_DURABILITY_TRANSIENT_LOCAL
};
typedef enum astra_rcl_qos_durability_t astra_rcl_qos_durability_t;

enum astra_rcl_qos_liveliness_t
{
    ASTRA_RCL_QOS_LIVELINESS_AUTOMATIC = 0,
    ASTRA_RCL_QOS_LIVELINESS_MANUAL_BY_TOPIC
};
typedef enum astra_rcl_qos_liveliness_t astra_rcl_qos_liveliness_t;

/// The six QoS dimensions of the user model, one to one onto astra::rmw::Qos
/// (docs/00-system-architecture.md §8, docs/02-wire-protocol.md §6).
///
/// Durations are nanoseconds; 0 means "not set" exactly as in astra::rmw::Qos
/// (deadline: do not detect, lifespan: unlimited, lease: backend default).
/// A value is only usable after it was validated against ASTRA_RCL_RET_*:
/// ASTRA_RCL_QOS_HISTORY_KEEP_LAST with depth 0 and any negative duration are
/// rejected with ASTRA_RCL_RET_INVALID_ARGUMENT.
struct astra_rcl_qos_t
{
    astra_rcl_qos_history_t history;
    astra_rcl_qos_reliability_t reliability;
    astra_rcl_qos_durability_t durability;
    uint32_t depth;
    int64_t deadline_ns;
    int64_t lifespan_ns;
    astra_rcl_qos_liveliness_t liveliness;
    int64_t liveliness_lease_ns;
};
typedef struct astra_rcl_qos_t astra_rcl_qos_t;

/// The default QoS: reliable, volatile, keep-last depth 10, no deadlines.
ASTRA_RCL_EXPORT astra_rcl_qos_t astra_rcl_qos_default(void);

/// Zero a serialized message and copy @p allocator into it (a null allocator
/// means the process default). Returns ASTRA_RCL_RET_INVALID_ARGUMENT for a
/// null @p message.
ASTRA_RCL_EXPORT astra_rcl_ret_t astra_rcl_serialized_message_init(astra_rcl_serialized_message_t* message,
                                                                   const astra_rcl_allocator_t* allocator);

/// Release the buffer through the message's own allocator and zero the struct.
/// Idempotent: a null pointer, an all-zero message and a second call are OK.
ASTRA_RCL_EXPORT astra_rcl_ret_t astra_rcl_serialized_message_fini(astra_rcl_serialized_message_t* message);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* ASTRA_RCL_TYPES_HPP_ */
