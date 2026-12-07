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
#ifndef ASTRA_IDL_IDL_TYPE_DESCRIPTOR_HPP_
#define ASTRA_IDL_IDL_TYPE_DESCRIPTOR_HPP_

#include <cstddef>
#include <cstdint>

namespace astra
{
    namespace typesupport
    {
        /// Kind of one IDL member; the value stored in FieldDescriptor::kind.
        ///
        /// docs/08-type-model.md §2 freezes this list: it is the internal ABI between
        /// the generator (S1) and the CDR codec (S2). Entries may be appended, the
        /// meaning of an existing one may not change.
        enum class FieldKind : std::uint8_t
        {
            kBool,
            kInt8,
            kUInt8,
            kInt16,
            kUInt16,
            kInt32,
            kUInt32,
            kInt64,
            kUInt64,
            kFloat32,
            kFloat64,
            kChar8,
            kString8,
            kEnum,
            kStruct,
            kUnion,
            kSequence,
            kArray,
            kMap
        };

        /// IDL extensibility of a type (@final / @appendable / @mutable).
        enum class Extensibility : std::uint8_t
        {
            kFinal,
            kAppendable,
            kMutable
        };

        struct TypeDescriptor;

        /// One member of a generated C++ type (docs/08-type-model.md §2).
        ///
        /// Every pointer refers to static storage: the generated <stem>_types.cc
        /// holds the character arrays, the member tables and one TypeDescriptor per
        /// type, so an instance of this struct lives as long as the program.
        struct FieldDescriptor
        {
            const char* name;              ///< IDL member name
            std::uint32_t id;              ///< @id; the zero based declaration index when absent
            FieldKind kind;                ///< kind of the member itself
            bool is_optional;              ///< @optional presence (docs/08-type-model.md §5)
            std::int32_t bound;            ///< sequence/array/map upper bound; -1 when unbounded
            const TypeDescriptor* element; ///< sequence/array element, the referenced struct or enum,
                                           ///< or the map key
            const TypeDescriptor* next;    ///< map value; nullptr otherwise
            FieldKind element_kind;        ///< kind of the element (the key for a map) when @c kind is
                                           ///< kSequence/kArray/kMap, and @c element points at its
                                           ///< descriptor when that element is a struct, enum or union;
                                           ///< kBool otherwise, where it carries no meaning
                                           ///< (docs/08-type-model.md §7.1)
        };

        /// The runtime schema of one generated type (docs/08-type-model.md §2).
        ///
        /// doc8 field order is normative: literal_names/literal_values/literal_count
        /// carry the enumerators of an enum and stay empty for a struct,
        /// discriminator_kind is the union switch type (unions are rejected by the
        /// generator in S1, so generated tables always carry kBool there).
        struct TypeDescriptor
        {
            const char* full_name;               ///< IDL fully qualified name, i.e. the DDS type_name
            Extensibility extensibility;         ///< @final / @appendable / @mutable
            bool is_enum;                        ///< true for an IDL enumeration
            const FieldDescriptor* fields;       ///< struct members in declaration order
            std::size_t field_count;
            const char* const* literal_names;    ///< enumerators, declaration order
            const std::int32_t* literal_values;
            std::size_t literal_count;
            FieldKind discriminator_kind;        ///< union switch type; unused for structs and enums
            /// Wire identity of the type: exactly 32 lowercase hexadecimal characters
            /// (docs/02-wire-protocol.md §5), the same digest the Python projection carries
            /// as `__astra_schema_hash__` (docs/design/astra_idl.md "schema hash").
            ///
            /// Appended at the tail, which docs/08-type-model.md §6 allows. A table written
            /// by hand may leave it null; a generated table always carries it, and the
            /// TypeSupportPtr adapter refuses a table that does not
            /// (docs/design/astra_typesupport.md "IDL 类型支持").
            const char* schema_hash;
        };

        /// The XCDR1 codec of one generated type, astra::typesupport::TypeSupport&lt;T&gt;,
        /// lives in astra/typesupport/idl_type_support.hpp (docs/08-type-model.md §5) and is
        /// deliberately NOT declared here.
        ///
        /// Why: a member alias -- or a forward declaration of the template -- buys nothing
        /// here. The codec finds the schema table of T through the ADL hook
        /// astra_idl_type_descriptor(const T*) that every generated header declares, and
        /// generated code reaches the codec through the ops table of
        /// astra/idl/idl_type_support_ops.hpp (docs/design/astra_typesupport.md §9.10), so
        /// a caller writes astra::typesupport::TypeSupport&lt;T&gt; itself, in the one
        /// translation unit that instantiates it. Naming it here would only enlarge the
        /// surface a generated header carries and tie the struct to a codec it does not
        /// use (docs/08-type-model.md §3.1).
        ///
        /// This used to be a hard constraint instead: the alias named a template that
        /// collided with the erased runtime class of the same name, so any generated
        /// header next to astra/rclcpp/rclcpp.hpp would have failed to compile
        /// (docs/03-decisions.md D23). The rename to TypeSupportHandle removed the
        /// conflict; the alias stays out because it is unnecessary, not because it is
        /// impossible.

    } // namespace typesupport
} // namespace astra

#endif // ASTRA_IDL_IDL_TYPE_DESCRIPTOR_HPP_
