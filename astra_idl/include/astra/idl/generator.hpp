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
#ifndef ASTRA_IDL_GENERATOR_HPP_
#define ASTRA_IDL_GENERATOR_HPP_

#include <string>
#include <vector>

namespace astra
{
    namespace idl
    {

        /// A .proto file that produced no .astra.* pair, with the reason printed by
        /// the astra_gen command line tool.
        struct SkippedFile
        {
            /// Name as it appears in the descriptor set, e.g. "astra/msg/v1/enums.proto".
            std::string file_name;
            /// Human readable reason, e.g. "no message definitions (enums: 2, services: 1)".
            std::string reason;
        };

        /// Result of one generator run.
        struct GenerateResult
        {
            /// Generated file names relative to the output directory, in emission order
            /// (each message bearing .proto file contributes its .astra.hpp followed by
            /// its .astra.cc; .proto files are processed in file name order).
            std::vector<std::string> written;
            /// .proto files without messages, sorted by file name. Nothing is written for
            /// them, which docs/02-wire-protocol.md relies on: a message free file costs
            /// nothing at runtime.
            std::vector<SkippedFile> skipped;
            /// Empty on success; otherwise a locatable diagnostic ("file 'x.proto': ...",
            /// with the import line when the descriptor still has SourceCodeInfo).
            std::string error;

            bool ok() const noexcept { return error.empty(); }
        };

        /// Generate "&lt;stem&gt;.astra.hpp" and "&lt;stem&gt;.astra.cc" for every non
        /// "google/" .proto file of the descriptor set at @p descriptor_path.
        ///
        /// Preconditions: @p descriptor_path names a serialized
        /// google.protobuf.FileDescriptorSet produced by
        /// "protoc --descriptor_set_out --include_imports" (imports of the listed
        /// files must be inside the set, otherwise the closure cannot be hashed);
        /// @p output_dir is a writable directory or a path that can be created.
        ///
        /// Postconditions on success: the returned result holds every written file
        /// name and every skipped file; the output is a pure function of the
        /// descriptor set bytes, so running twice produces byte identical files. On
        /// failure the result's error is set, ok() is false, and files written before
        /// the failing file may already exist in @p output_dir (the generator does not
        /// roll back).
        ///
        /// Thread safety: generate() itself is reentrant (no global state), but two
        /// concurrent runs writing into the same @p output_dir race on the files.
        GenerateResult generate(const std::string& descriptor_path, const std::string& output_dir);

    } // namespace idl
} // namespace astra

#endif // ASTRA_IDL_GENERATOR_HPP_
