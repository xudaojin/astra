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
#ifndef ASTRA_TYPESUPPORT_TYPE_SUPPORT_HPP_
#define ASTRA_TYPESUPPORT_TYPE_SUPPORT_HPP_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace astra
{
    namespace typesupport
    {

        /// Destroys a message created by TypeSupportHandle::create_message().
        ///
        /// The deleter is type erased on purpose: the runtime core (astra_rcl,
        /// astra_rmw) moves a @c void* message around and never learns its concrete
        /// type, so ownership must be released without a template argument. Every
        /// sample of this stack is an IDL generated aggregate (S6 retired the protobuf
        /// path), so the pointer is the aggregate itself and the release function below
        /// is the only way to destroy it. Passing any other pointer is undefined
        /// behaviour.
        struct MessageDeleter
        {
            /// How to release the message, i.e. the destroy function of the
            /// IdlTypeSupportOps table the message was created from.
            ///
            /// A TypeSupportHandle (astra/typesupport/idl_type_support_bridge.hpp) sets the
            /// release function of its own type here; there is no default, because with
            /// no common base class there is nothing a generic delete could dispatch
            /// through. It is a plain function pointer to static storage, so a message
            /// may outlive the TypeSupportHandle that created it.
            void (*destroy)(void* message) = nullptr;

            /// Releases @p message through destroy(); a null pointer is ignored (a failed
            /// create_message() returns one and it must be safe to destroy).
            ///
            /// A non-null message without a destroy function is a contract violation of
            /// the TypeSupportHandle that produced it: nothing can release it, so the call
            /// reports the violation in the calling thread's error state instead of
            /// calling a null function pointer. Every in-tree implementation sets
            /// destroy, so the path is unreachable from generated code.
            void operator()(void* message) const;
        };

        /// The runtime identity of one message type, plus its byte conversion.
        ///
        /// One instance per message type, created once (astra_idl generated code and
        /// the adapter of astra/typesupport/idl_type_support_bridge.hpp) and shared
        /// through TypeSupportPtr. Every accessor is const, so a single instance is
        /// safe to use from any number of threads as long as the implementation itself
        /// is.
        ///
        /// The one implementation of this interface is the IDL adapter: there is one
        /// message definition in this stack since S6 (docs/03-decisions.md D22), so the
        /// class carries no second, format specific path.
        ///
        /// The name says what an instance is -- a handle to a type support -- and keeps it
        /// apart from astra::typesupport::TypeSupport&lt;T&gt;, the user facing codec class
        /// template of astra/typesupport/idl_type_support.hpp for the very same IDL type
        /// (docs/03-decisions.md D23). The two names are distinct, so a single translation
        /// unit may include both headers (asserted by test/test_type_support_handle_tu.cc);
        /// the split is now a dependency direction, not a name conflict.
        ///
        /// Type erasure contract: the @c void* message accepted by serialize(),
        /// deserialize() and returned by create_message() is a pointer to the generated
        /// aggregate of the type (the address of the whole sample, not of a base
        /// subobject -- an IDL sample has no base class). Implementations must accept
        /// both a user supplied message pointer and one produced by create_message().
        class TypeSupportHandle
        {
        public:
            virtual ~TypeSupportHandle();

            /// The fully qualified message name, for example "astra.msg.v1.VehicleState".
            ///
            /// Never null; the pointer stays valid for the lifetime of this object.
            virtual const char* type_name() const = 0;

            /// The schema hash as 32 lowercase hexadecimal characters
            /// (docs/02-wire-protocol.md §5).
            ///
            /// Never null; the pointer stays valid for the lifetime of this object.
            /// is_valid_schema_hash() is the predicate the registry applies to it.
            virtual const char* schema_hash() const = 0;

            /// Serialize @p message into @p buffer.
            ///
            /// On success @p buffer holds exactly the serialized bytes (empty for an
            /// empty message) and true is returned. On failure false is returned and the
            /// calling thread's rcutils error state is set; @p buffer is left empty in
            /// that case, so callers must always check the return value instead of the
            /// buffer size. Allocation failure of @p buffer itself propagates as
            /// std::bad_alloc (documented, not converted).
            virtual bool serialize(const void* message, std::vector<std::uint8_t>& buffer) const = 0;

            /// Deserialize @p size bytes at @p data into @p message.
            ///
            /// The hot path: it takes the caller's pointer and length directly, so no
            /// copy of the input is made anywhere on the way in. @p data may only be
            /// null when @p size is 0 (an empty message serializes to zero bytes).
            /// Returns false and sets the error state when the bytes are not a valid
            /// encoding of this type; implementations must not throw for malformed
            /// input. On failure the contents of @p message are unspecified (partially
            /// parsed) and the caller must discard it.
            virtual bool deserialize(const std::uint8_t* data, std::size_t size, void* message) const = 0;

            /// Convenience overload for an owned buffer; forwards to the virtual
            /// pointer/length form without copying.
            bool deserialize(const std::vector<std::uint8_t>& buffer, void* message) const;

            /// Allocate a default constructed message of this type.
            ///
            /// Returns a null pointer (and sets the error state) when allocation or
            /// construction fails. The unique_ptr destroys the message through
            /// MessageDeleter, so the caller never needs the concrete type.
            virtual std::unique_ptr<void, MessageDeleter> create_message() const = 0;

            /// True when this type is compatible with the given wire identity.
            ///
            /// Each argument is compared verbatim, but only when it is non-null and
            /// non-empty: a null/empty argument means "not specified" and is skipped.
            /// matches(nullptr, nullptr) therefore returns true. Used by the runtime to
            /// drop samples whose type or schema does not match the subscription
            /// (docs/02-wire-protocol.md §3).
            bool matches(const char* type_name, const char* schema_hash) const;
        };

        /// Shared, immutable handle to a TypeSupportHandle: the one form in which the
        /// runtime (astra_rcl, astra_rmw, astra_rclcpp) carries a type support around. The
        /// interface is only reachable as const, so a single instance can be published to
        /// the registry and shared with any number of readers.
        using TypeSupportPtr = std::shared_ptr<const TypeSupportHandle>;

        /// True when @p hash is exactly 32 lowercase hexadecimal characters
        /// ([0-9a-f], no uppercase, no terminator inside the first 32 bytes).
        ///
        /// A null pointer, an empty string, a shorter or longer string and any
        /// character outside the lowercase hex alphabet are rejected.
        bool is_valid_schema_hash(const char* hash);

    } // namespace typesupport
} // namespace astra

#endif // ASTRA_TYPESUPPORT_TYPE_SUPPORT_HPP_
