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
#include "astra/typesupport/type_support.hpp"

#include <google/protobuf/message.h>

#include <cstddef>
#include <cstring>

namespace astra
{
    namespace typesupport
    {

        namespace
        {

            /// Length of a schema hash: hex(SHA-256(...))[0:32] (docs/02-wire-protocol.md §5).
            constexpr std::size_t kSchemaHashLength = 32;

            bool is_lowercase_hex(char character)
            {
                return (character >= '0' && character <= '9') || (character >= 'a' && character <= 'f');
            }

        } // namespace

        void MessageDeleter::operator()(void* message) const
        {
            if (message == nullptr)
            {
                return;
            }
            // create_message() stores the address of the Message base subobject, so the
            // virtual destructor runs for the concrete message and the allocation made by
            // new (std::nothrow) MessageT is released.
            delete static_cast<::google::protobuf::Message*>(message);
        }

        TypeSupport::~TypeSupport() = default;

        bool TypeSupport::deserialize(const std::vector<std::uint8_t>& buffer, void* message) const
        {
            return deserialize(buffer.data(), buffer.size(), message);
        }

        bool TypeSupport::matches(const char* type_name, const char* schema_hash) const
        {
            // The parameter names shadow the accessors, hence the explicit this->.
            if (type_name != nullptr && type_name[0] != '\0')
            {
                const char* own_type_name = this->type_name();
                if (own_type_name == nullptr || std::strcmp(own_type_name, type_name) != 0)
                {
                    return false;
                }
            }
            if (schema_hash != nullptr && schema_hash[0] != '\0')
            {
                const char* own_schema_hash = this->schema_hash();
                if (own_schema_hash == nullptr || std::strcmp(own_schema_hash, schema_hash) != 0)
                {
                    return false;
                }
            }
            return true;
        }

        bool is_valid_schema_hash(const char* hash)
        {
            if (hash == nullptr)
            {
                return false;
            }
            for (std::size_t i = 0; i < kSchemaHashLength; ++i)
            {
                // A shorter string is rejected here as well: its terminator is not hex.
                if (!is_lowercase_hex(hash[i]))
                {
                    return false;
                }
            }
            return hash[kSchemaHashLength] == '\0';
        }

    } // namespace typesupport
} // namespace astra
