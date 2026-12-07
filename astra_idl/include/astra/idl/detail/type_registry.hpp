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
#ifndef ASTRA_IDL_DETAIL_TYPE_REGISTRY_HPP_
#define ASTRA_IDL_DETAIL_TYPE_REGISTRY_HPP_

#include <string>
#include <vector>

#include "astra/idl/detail/idl_codegen.hpp"
#include "astra/idl/detail/idl_frontend.hpp"

namespace astra
{
    namespace idl
    {
        namespace detail
        {

            /// Schema version of the type registry (docs/09-type-registry.md §4.2).
            ///
            /// Fields may only be appended. A breaking change raises this number and
            /// keeps a reader for the old one, so an installed registry stays readable
            /// by a tool that was built against the previous layout.
            constexpr int kTypeRegistrySchemaVersion = 1;

            /// Directory (below the generator's output directory) of the registry.
            constexpr const char kTypeRegistryRoot[] = "types";

            /// The "types/&lt;stem&gt;/&lt;mangled&gt;.json" document of one type, as text.
            ///
            /// render_type_registry() writes it to disk and the Python projection of
            /// python_codegen.hpp embeds the very same text, so the JSON an installed tool
            /// reads and the schema a generated message class carries are one document
            /// rather than two renderings that could drift (docs/design/astra_rclpy.md §5).
            std::string render_type_document(const TypeModel& type, const std::string& idl_file);

            /// The wire identity of one type: hex(SHA-256(document))[0:32] over
            /// render_type_document(type, "") -- the registry document with the
            /// "idl_file" field left empty, i.e. exactly the text the Python projection
            /// embeds in `__astra_schema__`.
            ///
            /// One function, three projections (docs/design/astra_idl.md "schema hash"):
            /// the Python class carries it as __astra_schema_hash__, the generated C++
            /// TypeDescriptor carries it as `schema_hash`, and a consumer can recompute
            /// it from the installed registry JSON. They are the same number because
            /// they are the same digest over the same bytes; nothing here may be
            /// re-derived from the C++ table, which is a projection and not the source.
            std::string type_schema_hash(const TypeModel& type);

            /// Render the type registry of @p model (docs/09-type-registry.md):
            ///
            ///   types/index.json                        type_name -> relative path
            ///   types/<idl stem>/<mangled name>.json    one file per type
            ///
            /// and append every file to @p files, index.json last. The files are a
            /// projection of the same TypeModel the C++ headers and the schema tables of
            /// render_idl_types() come from, so there is one model and three projections
            /// rather than a second source of truth.
            ///
            /// <idl stem> and "idl_file" are the owner input of a type, i.e. the .idl
            /// whose <stem>_types.cc carries the descriptor -- the same grouping the
            /// schema tables use.
            ///
            /// The registry is cut along the *declaration*: only a type declared in one of
            /// the input .idl files of this run appears in index.json and in
            /// types/<stem>/. A type that is merely imported (#include) is described by the
            /// registry of the package that declares it, and a consumer merges the
            /// registries of the packages it has installed
            /// (docs/09-type-registry.md §2). The C++ headers, the schema tables and the
            /// descriptors are NOT cut: an imported type keeps being generated from the
            /// input that pulled it in, so a cross package member compiles and trips the
            /// same codec.
            ///
            /// The output is deterministic: one JSON object per line, fields in
            /// declaration order, index entries sorted by type name.
            bool render_type_registry(const FrontendResult& model, std::vector<RenderedIdlFile>* files,
                                      std::string* error);

        } // namespace detail
    } // namespace idl
} // namespace astra

#endif // ASTRA_IDL_DETAIL_TYPE_REGISTRY_HPP_
