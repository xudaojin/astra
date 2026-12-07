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
 * @date    2026-12-09
 *****************************************************************************/
#include "astra/typesupport/idl_type_support_bridge.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

#include "astra/rcutils/error_handling.hpp"

// The only translation unit of this module that sees the ops contract at all, and it
// deliberately never includes astra/typesupport/idl_type_support.hpp: the IDL codec is a
// class template over the same name this file's base class occupies, so the two live in
// separate translation units and meet only through astra::typesupport::IdlTypeSupportOps
// (docs/design/astra_typesupport.md §9.10).

namespace astra
{
    namespace typesupport
    {
        namespace
        {

            /// True when every function of @p ops is set.
            bool is_complete(const IdlTypeSupportOps& ops)
            {
                return ops.type_name != nullptr && ops.schema_hash != nullptr && ops.serialize != nullptr &&
                    ops.deserialize != nullptr && ops.create_message != nullptr && ops.destroy_message != nullptr;
            }

            /// The TypeSupportHandle of an IDL generated type: every virtual of this module's class
            /// forwarded to the generated table.
            ///
            /// The type erasure contract of TypeSupportHandle is preserved: serialize() accepts the
            /// concrete message pointer the caller already holds, deserialize() writes into
            /// one, and create_message() returns a message the MessageDeleter releases through
            /// the table's own destroy_message() (an IDL aggregate has no base class, so the
            /// table is the only thing that knows how to destroy the sample).
            class IdlTypeSupportAdapter final : public TypeSupportHandle
            {
            public:
                explicit IdlTypeSupportAdapter(const IdlTypeSupportOps& ops) noexcept : ops_(ops) {}

                const char* type_name() const override { return ops_.type_name(); }

                const char* schema_hash() const override { return ops_.schema_hash(); }

                bool serialize(const void* message, std::vector<std::uint8_t>& buffer) const override
                {
                    if (message == nullptr)
                    {
                        // The codec's own message for this case names the type, but it cannot
                        // be reached with a null sample: its serializer dereferences it first.
                        ASTRA_RCUTILS_SET_ERROR("astra_typesupport: %s: serialize: message is null",
                                               ops_.type_name());
                        buffer.clear();
                        return false;
                    }
                    buffer.clear();
                    return ops_.serialize(message, &buffer);
                }

                bool deserialize(const std::uint8_t* data, std::size_t size, void* message) const override
                {
                    return ops_.deserialize(data, size, message);
                }

                std::unique_ptr<void, MessageDeleter> create_message() const override
                {
                    void* message = ops_.create_message();
                    if (message == nullptr)
                    {
                        ASTRA_RCUTILS_SET_ERROR("astra_typesupport: %s: create_message: out of memory",
                                               ops_.type_name());
                        return std::unique_ptr<void, MessageDeleter>(nullptr, MessageDeleter());
                    }
                    MessageDeleter deleter;
                    deleter.destroy = ops_.destroy_message;
                    return std::unique_ptr<void, MessageDeleter>(message, deleter);
                }

            private:
                IdlTypeSupportOps ops_;
            };

        } // namespace

        TypeSupportPtr make_idl_type_support(const IdlTypeSupportOps& ops)
        {
            if (!is_complete(ops))
            {
                ASTRA_RCUTILS_SET_ERROR(
                    "astra_typesupport: an IDL TypeSupportOps table carries a null function pointer");
                return nullptr;
            }
            if (!is_valid_schema_hash(ops.schema_hash()))
            {
                ASTRA_RCUTILS_SET_ERROR(
                    "astra_typesupport: %s: schema hash '%s' is not 32 lowercase hexadecimal characters",
                    ops.type_name(), ops.schema_hash() == nullptr ? "" : ops.schema_hash());
                return nullptr;
            }
            return std::make_shared<const IdlTypeSupportAdapter>(ops);
        }

    } // namespace typesupport
} // namespace astra
