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
#ifndef ASTRA_IDL_DETAIL_IDL_FRONTEND_HPP_
#define ASTRA_IDL_DETAIL_IDL_FRONTEND_HPP_

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "astra/idl/idl_type_descriptor.hpp"

namespace astra
{
    namespace idl
    {
        namespace detail
        {

            /// One member of a generated C++ type.
            ///
            /// This is the generator's own model: the idlc AST (an internal, unversioned
            /// Cyclone API) never leaves idl_frontend.cc, so code generation only ever
            /// sees these plain values. The mapping to the runtime ABI of
            /// docs/08-type-model.md §2 is one to one (FieldDescriptor is filled from a
            /// FieldModel).
            struct FieldModel
            {
                /// IDL member name.
                std::string name;
                /// @id when the member carries one, otherwise its zero based declaration
                /// index inside the enclosing struct (docs/08-type-model.md §2).
                std::uint32_t id = 0;
                /// Kind of the member itself: kSequence/kArray for a container, the
                /// element kind for everything else.
                typesupport::FieldKind kind = typesupport::FieldKind::kBool;
                /// @optional presence.
                bool is_optional = false;
                /// Upper bound of a sequence (its maximum) or of an array (its size); -1
                /// when unbounded. A bounded IDL string keeps -1: the bound is not part of
                /// the runtime ABI (the generated member is a std::string either way).
                std::int32_t bound = -1;
                /// Element kind of a sequence or array; equal to @c kind for other members.
                typesupport::FieldKind element_kind = typesupport::FieldKind::kBool;
                /// IDL fully qualified name of the referenced struct or enum (the member
                /// itself, or the element of a container); empty for primitive members.
                std::string element_name;
            };

            /// One enumerator of an IDL enumeration.
            struct LiteralModel
            {
                std::string name;
                std::int32_t value = 0;
            };

            /// One generated type: a struct (fields) or an enum (literals).
            struct TypeModel
            {
                /// IDL fully qualified name with "::" separators, e.g.
                /// "aos::status::msg::StatusSnapshot". This is also the DDS type_name.
                std::string full_name;
                bool is_enum = false;
                typesupport::Extensibility extensibility = typesupport::Extensibility::kFinal;
                /// Struct members in declaration order; empty for an enum.
                std::vector<FieldModel> fields;
                /// Enumerators in declaration order; empty for a struct.
                std::vector<LiteralModel> literals;
                /// Index into FrontendResult::inputs of the .idl whose <stem>_types.cc
                /// defines this descriptor: the file that declares the type, or the first
                /// input that pulled it in through #include when no input declares it.
                std::size_t owner = 0;
                /// The .idl the declaration was read from (absolute when the editor gave
                /// an absolute path); diagnostics only.
                std::string declared_in;
                /// True when declared_in is one of FrontendResult::inputs, i.e. this run
                /// declares the type instead of only pulling it in through #include.
                ///
                /// The registry projection is cut along this line
                /// (docs/09-type-registry.md §2): the package that declares a type is the
                /// one whose index.json lists it, and a package that only imports it leaves
                /// the entry to that owner. owner stays the file that generates the
                /// descriptor either way.
                bool declared_in_input = false;
            };

            /// Result of one frontend run.
            struct FrontendResult
            {
                /// Types in first seen order, one entry per distinct fully qualified name.
                /// A module that was reopened (the normal case with #include) contributes
                /// to one scope instead of duplicating types.
                std::vector<TypeModel> types;
                /// Absolute input .idl paths in listing order.
                std::vector<std::string> inputs;
                /// Locatable diagnostic "&lt;file&gt;:&lt;line&gt;: &lt;reason&gt;"; empty on success.
                std::string error;

                bool ok() const noexcept { return error.empty(); }
            };

            /// Parse every .idl of @p idl_paths and return the merged type model.
            ///
            /// Each input is preprocessed on its own (cpp -x c -E, so #include is
            /// expanded and #line markers keep every diagnostic pointing at the original
            /// file and line) and parsed with the Cyclone IDL AST library. Modules are
            /// merged by fully qualified name across the whole run, so a type is
            /// described exactly once even when it is reachable through several inputs.
            ///
            /// @p include_dirs are handed to the preprocessor as -I roots; the directory
            /// of each input is added as well.
            ///
            /// Rejected on purpose (docs/design/astra_idl.md): @mutable, IDL 4.2 map&lt;K,V&gt;
            /// (the vendored idlc has no map), union, bitmask, wchar/wstring and
            /// multidimensional arrays. Every rejection names the file and the line.
            ///
            /// Thread safety: not thread safe. Parsing redirects the process wide stderr
            /// to capture the parser's diagnostics, so concurrent calls interleave.
            FrontendResult parse_idl(const std::vector<std::string>& idl_paths,
                                     const std::vector<std::string>& include_dirs);

            /// "aos::status::msg::DeviceInfo" -> "aos_status_msg_DeviceInfo", the symbol
            /// prefix of the generated descriptor and of the generated header name.
            std::string mangled_name(const std::string& full_name);

        } // namespace detail
    } // namespace idl
} // namespace astra

#endif // ASTRA_IDL_DETAIL_IDL_FRONTEND_HPP_
