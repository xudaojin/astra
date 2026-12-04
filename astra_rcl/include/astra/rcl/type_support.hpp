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
#ifndef ASTRA_RCL_TYPE_SUPPORT_HPP_
#define ASTRA_RCL_TYPE_SUPPORT_HPP_

/// The C vtable that binds a message type to the runtime (docs/design/astra_rcl.md §3.2).
///
/// This is the only place where astra_rcl learns about a message type, and it
/// learns it without any C++ type: the runtime never includes astra_typesupport,
/// never sees protobuf and never instantiates a template, so a new message type
/// needs no change here and no recompilation of this module (§6).

#include "astra/rcl/types.hpp"

#ifdef __cplusplus
extern "C" {
#endif

/// The runtime identity of one message type plus its byte conversion.
///
/// Filled in by the layer that owns the concrete type (astra_idl generated code,
/// a C binding, a test fixture) and handed to
/// astra_rcl_publisher_init()/astra_rcl_subscription_init(), which copy the
/// struct by value. The caller keeps ownership of everything the pointers refer
/// to and must keep @c type_name and @c schema_hash valid, unchanged and
/// distinct-looking for the lifetime of every publisher and subscription created
/// from this description; rcl copies both strings at init, so only the string
/// contents (not the buffers) must survive that long.
typedef struct astra_rcl_message_type_support_t
{
    /// Fully qualified message name, for example "astra.msg.v1.VehicleState"
    /// (docs/02-wire-protocol.md §3). Must be non-null and non-empty.
    const char* type_name;
    /// Exactly 32 lowercase hexadecimal characters (docs/02-wire-protocol.md §5).
    /// This is the only type-mismatch defence of the wire protocol, so it must be
    /// the same value the publisher side used for the same type.
    const char* schema_hash;

    /// Serialize @p message into @p out.
    ///
    /// On success @c out->buffer holds the bytes and @c out->size their count;
    /// @c out->capacity is the allocated size of the buffer. The implementation
    /// allocates through @p allocator (which is never null and always valid) and
    /// must NOT free or reuse the buffer that @c out may already hold: rcl always
    /// hands over a zeroed, empty message and releases the result itself with
    /// astra_rcl_serialized_message_fini(). An empty (but valid) message is a
    /// zero-length buffer.
    ///
    /// Returns false on failure; rcl then reports ASTRA_RCL_RET_SERIALIZE_FAILED
    /// and sends nothing. Must not throw and must not abort.
    bool (*serialize)(const void* message, astra_rcl_serialized_message_t* out, const astra_rcl_allocator_t* allocator);

    /// Parse @p in into @p message.
    ///
    /// @p in is a read-only view: @c buffer is valid for @c size bytes and
    /// @c capacity equals @c size. The @c allocator field is NOT meaningful here
    /// (rcl passes a zeroed one) and the implementation must not free
    /// @c in->buffer. Returns false when the bytes are not a valid encoding of
    /// this type; rcl then reports ASTRA_RCL_RET_DESERIALIZE_FAILED and the caller
    /// must treat the message contents as unspecified. Must not throw.
    bool (*deserialize)(const astra_rcl_serialized_message_t* in, void* message);

    /// Allocate a default constructed message of this type, or null on failure.
    /// The pointer is released by @c destroy_message. Optional: rcl itself never
    /// calls it (it only moves the caller's pointer), so a host that owns message
    /// allocation may leave it null.
    void* (*create_message)(void);

    /// Destroy a message returned by @c create_message. Must ignore null.
    void (*destroy_message)(void* message);

    /// Private to the caller (rclcpp stores its TypeSupportPtr here). rcl copies
    /// the field and never dereferences it.
    void* impl;
} astra_rcl_message_type_support_t;

/// True when @p description can be handed to publisher/subscription init.
///
/// Requires @c serialize and @c deserialize to be non-null, @c type_name to be
/// non-null and non-empty and @c schema_hash to be exactly 32 lowercase
/// hexadecimal characters (docs/02-wire-protocol.md §5). @c create_message,
/// @c destroy_message and @c impl are not part of the predicate.
ASTRA_RCL_EXPORT bool astra_rcl_message_type_support_is_valid(const astra_rcl_message_type_support_t* description);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* ASTRA_RCL_TYPE_SUPPORT_HPP_ */
