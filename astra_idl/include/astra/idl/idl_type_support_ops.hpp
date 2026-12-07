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
#ifndef ASTRA_IDL_IDL_TYPE_SUPPORT_OPS_HPP_
#define ASTRA_IDL_IDL_TYPE_SUPPORT_OPS_HPP_

/// The Type-erased byte conversion of one generated IDL type
/// (`docs/design/astra_typesupport.md` "IDL -> TypeSupportPtr").

#include <cstddef>
#include <cstdint>
#include <vector>

namespace astra
{
    namespace typesupport
    {

        /// What one generated C++ type can do for astra_typesupport, in C terms.
        ///
        /// astra_typesupport::TypeSupportHandle (the type erased handle the runtime core
        /// moves around) is a plain class, while the XCDR1 codec of an IDL type,
        /// astra::typesupport::TypeSupport&lt;T&gt;, only exists where it is instantiated.
        /// This struct is the seam between them: generated code fills one table per type
        /// out of functions that speak only `void*` and `std::vector<std::uint8_t>`,
        /// and astra_typesupport wraps that table in an adaptation of its own class
        /// without ever seeing the codec header. That keeps the codec out of every
        /// translation unit that only moves samples around -- a layering choice, not a
        /// name conflict (docs/03-decisions.md D23)
        /// (docs/design/astra_typesupport.md §9.10).
        ///
        /// Every pointer refers to static storage and is never null in a generated table.
        /// The contract of each function is the one astra_typesupport::TypeSupportHandle
        /// documents for the corresponding accessor or method.
        struct IdlTypeSupportOps
        {
            /// The fully qualified IDL name, i.e. the DDS type_name of the type.
            const char* (*type_name)();

            /// The 32 lowercase hexadecimal schema hash the type was generated with.
            const char* (*schema_hash)();

            /// Serialize @c message into @p buffer; false (and the rcutils error state) on
            /// failure, @p buffer left empty.
            bool (*serialize)(const void* message, std::vector<std::uint8_t>* buffer);

            /// Parse @p size bytes at @p data into @c message; false on malformed input.
            bool (*deserialize)(const std::uint8_t* data, std::size_t size, void* message);

            /// A default constructed message of this type, or null when allocation failed.
            void* (*create_message)();

            /// Release a message returned by @c create_message; must ignore null.
            void (*destroy_message)(void* message);
        };

    } // namespace typesupport
} // namespace astra

#endif // ASTRA_IDL_IDL_TYPE_SUPPORT_OPS_HPP_
