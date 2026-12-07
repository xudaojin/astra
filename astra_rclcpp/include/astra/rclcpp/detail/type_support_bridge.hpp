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
#ifndef ASTRA_RCLCPP_DETAIL_TYPE_SUPPORT_BRIDGE_HPP_
#define ASTRA_RCLCPP_DETAIL_TYPE_SUPPORT_BRIDGE_HPP_

/// The bridge from astra::typesupport::TypeSupportHandle to the C vtable of
/// astra_rcl (`docs/design/astra_rclcpp.md` §4.2).

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>
#include <vector>

#include "astra/rcl/type_support.hpp"
#include "astra/rclcpp/detail/rcl_call_scope.hpp"
#include "astra/typesupport/type_support.hpp"

namespace astra
{
    namespace rclcpp
    {
        namespace detail
        {

            /// Serialize the message the current RclCallScope names into @p out.
            ///
            /// The bytes are produced by the entity's own TypeSupportHandle, so a decorated
            /// TypeSupportHandle (for example the counting wrapper of the test suite) sees every
            /// serialize() this layer performs. Any exception from the TypeSupportHandle becomes
            /// a false return, which astra_rcl reports as ASTRA_RCL_RET_SERIALIZE_FAILED.
            inline bool BridgeSerialize(const void* message, astra_rcl_serialized_message_t* out,
                                        const astra_rcl_allocator_t* allocator)
            {
                const typesupport::TypeSupportPtr* current = RclCallScope::current();
                if (current == nullptr || !*current || message == nullptr || out == nullptr || allocator == nullptr)
                {
                    return false;
                }
                std::vector<std::uint8_t> bytes;
                try
                {
                    if (!(*current)->serialize(message, bytes))
                    {
                        return false;
                    }
                }
                catch (...)
                {
                    return false;
                }
                out->buffer = nullptr;
                out->size = bytes.size();
                out->capacity = 0;
                if (bytes.empty())
                {
                    return true;
                }
                void* storage = allocator->allocate(allocator->state, bytes.size());
                if (storage == nullptr)
                {
                    out->size = 0;
                    return false;
                }
                std::memcpy(storage, bytes.data(), bytes.size());
                out->buffer = static_cast<std::uint8_t*>(storage);
                out->capacity = bytes.size();
                return true;
            }

            /// Parse @p in with the current RclCallScope's TypeSupportHandle into @p message.
            inline bool BridgeDeserialize(const astra_rcl_serialized_message_t* in, void* message)
            {
                const typesupport::TypeSupportPtr* current = RclCallScope::current();
                if (current == nullptr || !*current || in == nullptr || message == nullptr)
                {
                    return false;
                }
                try
                {
                    return (*current)->deserialize(in->buffer, in->size, message);
                }
                catch (...)
                {
                    return false;
                }
            }

            /// The vtable handed to astra_rcl_publisher_init() and
            /// astra_rcl_subscription_init() for @p type_support.
            ///
            /// The struct is copied by value by rcl, so the returned object may be a
            /// temporary; the two strings stay valid because the caller keeps
            /// @p type_support alive for the lifetime of the entity.
            inline astra_rcl_message_type_support_t
            MakeTypeSupportVtable(const typesupport::TypeSupportPtr& type_support)
            {
                astra_rcl_message_type_support_t description{};
                description.type_name = type_support->type_name();
                description.schema_hash = type_support->schema_hash();
                description.serialize = &BridgeSerialize;
                description.deserialize = &BridgeDeserialize;
                // rcl never calls create_message/destroy_message itself (it only moves the
                // caller's pointer), so a null message factory is the documented "the host
                // owns message allocation" case.
                description.create_message = nullptr;
                description.destroy_message = nullptr;
                description.impl = nullptr;
                return description;
            }

        } // namespace detail
    } // namespace rclcpp
} // namespace astra

#endif // ASTRA_RCLCPP_DETAIL_TYPE_SUPPORT_BRIDGE_HPP_
