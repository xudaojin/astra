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
#ifndef ASTRA_RCL_SAMPLE_HPP_
#define ASTRA_RCL_SAMPLE_HPP_

/// A sample as it crossed the wire: the envelope of one message plus its payload
/// bytes, before any message type turns those bytes into a message
/// (docs/design/astra_rcl.md §3.10, docs/02-wire-protocol.md §1).
///
/// astra_rcl_take() is the typed half of the reader: it deserializes into a message
/// of the subscription's type and therefore needs that type at link time. This header
/// is the other half. It hands over what the transport actually delivered - the type
/// identity, the sequence number, the producer's publish time and the payload - so a
/// diagnostic tool can describe a topic it has no compiled message type for, and can
/// optionally decode the bytes later with a TypeSupportHandle it found at run time.

#include "astra/rcl/subscription.hpp"
#include "astra/rcl/types.hpp"

#ifdef __cplusplus
extern "C" {
#endif

/// One received sample, envelope included.
struct astra_rcl_sample_t
{
    /// Business type of the sample, NUL terminated, owned by this struct.
    char* type_name;
    /// Schema hash of that type, NUL terminated, owned by this struct.
    char* schema_hash;
    /// Sequence number the producer stamped; 0 when it left it unset.
    int64_t sequence_number;
    /// Publish time of the producer, seconds part of the Unix epoch.
    int64_t stamp_sec;
    /// Publish time, nanoseconds part; in [0, 1e9) when the producer set it.
    uint32_t stamp_nanosec;
    /// Payload bytes, allocated through @c payload.allocator and owned by this struct.
    astra_rcl_serialized_message_t payload;
};
typedef struct astra_rcl_sample_t astra_rcl_sample_t;

/// Zero @p sample and adopt @p allocator (a null allocator means the process default).
///
/// Errors: ASTRA_RCL_RET_INVALID_ARGUMENT (null @p sample), ASTRA_RCL_RET_INVALID_STATE
/// (@p sample still holds a sample: it must be fini'd first).
ASTRA_RCL_EXPORT astra_rcl_ret_t astra_rcl_sample_init(astra_rcl_sample_t* sample,
                                                       const astra_rcl_allocator_t* allocator);

/// Release the strings and the payload through the sample's allocator and zero the
/// struct. Idempotent.
///
/// Errors: ASTRA_RCL_RET_INVALID_ARGUMENT (null @p sample).
ASTRA_RCL_EXPORT astra_rcl_ret_t astra_rcl_sample_fini(astra_rcl_sample_t* sample);

/// Take the oldest buffered sample into @p sample, envelope included, without blocking.
///
/// The subscription must have been created with astra_rcl_subscription_init() like
/// any other reader; this function simply never calls the message type's
/// deserializer, so a caller that left the vtable's create/deserialize hooks empty
/// still reads whole samples. The type guard of astra_rcl_take() applies unchanged: a
/// sample whose type_name or schema_hash differs from the subscription's is dropped
/// and reported as ASTRA_RCL_RET_MESSAGE_TYPE_MISMATCH with @p taken false.
///
/// @param[out] taken set to true when a sample was copied into @p sample, false in
///             every other case (empty queue, mismatch, failure).
///
/// @p sample is cleared first, so bytes of an earlier call never leak into this one.
///
/// Errors: ASTRA_RCL_RET_INVALID_ARGUMENT (null @p sample or @p taken),
/// ASTRA_RCL_RET_NOT_INITIALIZED, ASTRA_RCL_RET_MESSAGE_TYPE_MISMATCH,
/// ASTRA_RCL_RET_BAD_ALLOC, ASTRA_RCL_RET_ERROR. An empty queue is ASTRA_RCL_RET_OK
/// with @c taken false.
ASTRA_RCL_EXPORT astra_rcl_ret_t astra_rcl_take_serialized(astra_rcl_subscription_t* subscription,
                                                           astra_rcl_sample_t* sample, bool* taken);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* ASTRA_RCL_SAMPLE_HPP_ */
