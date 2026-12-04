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
#ifndef ASTRA_IDL_SCHEMA_HASH_HPP_
#define ASTRA_IDL_SCHEMA_HASH_HPP_

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include <google/protobuf/descriptor.pb.h>

namespace astra
{
    namespace idl
    {

        /// Characters of hex(SHA-256(...)) kept by docs/02-wire-protocol.md §5.
        inline constexpr std::size_t kSchemaHashLength = 32;

        /// True when @p file_name belongs to the protobuf runtime (prefix "google/").
        ///
        /// Those files are never generated and never hashed: their layout must not
        /// influence an Astra message's schema hash.
        bool is_google_file(std::string_view file_name);

        /// The FileDescriptorProto named @p name, or null when the set does not hold it.
        const google::protobuf::FileDescriptorProto* find_file(const google::protobuf::FileDescriptorSet& set,
                                                               std::string_view name);

        /// Dependency first order of the closure of @p file_name (topological order,
        /// files of one layer sorted by name).
        ///
        /// The closure is the file itself plus every transitive import; "google/"
        /// files are traversed (their imports matter) but never emitted. The result is
        /// independent of the order the files happen to have inside @p set.
        ///
        /// Fails (returns false and writes @p error) when a file of the closure is
        /// missing from @p set or when the imports form a cycle; @p error names the
        /// offending file (and the import line when the descriptor carries source
        /// information).
        bool dependency_order(const google::protobuf::FileDescriptorSet& set, const std::string& file_name,
                              std::vector<std::string>* order, std::string* error);

        /// docs/02-wire-protocol.md §5: hex_lower(SHA-256(payload))[0:32] where payload
        /// is one FileDescriptorSet serialized once. That set holds the dependency first
        /// closure (@p file_name plus its transitive non "google/" imports, topological
        /// order, same layer by file name) with SourceCodeInfo cleared on every file.
        bool compute_schema_hash(const google::protobuf::FileDescriptorSet& set, const std::string& file_name,
                                 std::string* hash, std::string* error);

    } // namespace idl
} // namespace astra

#endif // ASTRA_IDL_SCHEMA_HASH_HPP_
