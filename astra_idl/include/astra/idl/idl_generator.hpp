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
#ifndef ASTRA_IDL_IDL_GENERATOR_HPP_
#define ASTRA_IDL_IDL_GENERATOR_HPP_

#include <string>
#include <vector>

namespace astra
{
    namespace idl
    {

        /// Result of one IDL generation run: the files written, the inputs that carried
        /// nothing to emit, and the first error.
        struct GenerateIdlResult
        {
            /// Generated file names relative to the output directory, in emission order:
            /// one header per type first, then one "&lt;stem&gt;_types.cc" per input .idl,
            /// then the type registry of docs/09-type-registry.md ("types/&lt;stem&gt;/&lt;mangled&gt;.json"
            /// per type, "types/index.json" last).
            std::vector<std::string> written;
            /// Fully qualified names of the generated types, in declaration order.
            std::vector<std::string> type_names;
            /// Empty on success; otherwise "&lt;file&gt;:&lt;line&gt;: &lt;reason&gt;".
            std::string error;

            bool ok() const noexcept { return error.empty(); }
        };

        /// Generate C++ types plus their schema tables for every .idl of @p idl_files.
        ///
        /// One header per type:
        ///
        ///   namespace aos { namespace status { namespace msg {
        ///   struct DeviceInfo
        ///   {
        ///       std::string model;
        ///       int32_t cores = 0;
        ///       // ...
        ///   };
        ///   extern const ::astra::typesupport::TypeDescriptor DeviceInfo_descriptor;
        ///   extern "C" const struct dds_topic_descriptor aos_status_msg_DeviceInfo_desc;
        ///   } } }
        ///
        /// and one "&lt;stem&gt;_types.cc" per input .idl holding the TypeDescriptor (and, for
        /// an enum, the literal table) of the types that file declares. A type reachable
        /// twice through #include is described exactly once.
        ///
        /// The same run also writes the type registry of docs/09-type-registry.md below
        /// @p output_dir: "types/index.json" (type name -> relative path) and one JSON per
        /// type. It is a projection of the same TypeModel the headers and the schema
        /// tables come from, i.e. the equivalent of an installed ROS message package --
        /// a tool decodes a payload from the JSON alone, without linking the C++ type.
        /// astra_generate_idl_types() installs it into share/astra/types.
        ///
        /// Every struct also carries the ADL hooks astra_idl_dds_descriptor(const T*) and
        /// astra_idl_type_descriptor(const T*). The first returns the dds_topic_descriptor_t
        /// idlc generates from the same .idl (the real DDS type of T, see
        /// docs/design/astra_idl.md "IDL 生成路径"), the second the schema table. Both are
        /// forward declared only, so a generated header never includes dds/dds.h or any
        /// other astra_typesupport header; the flattened C symbol of the descriptor
        /// ("aos_status_msg_DeviceInfo_desc") is computed by the generator, never by hand.
        ///
        /// @p include_dirs are the -I roots of the preprocessor; the directory of each
        /// input is added automatically. @p output_dir is created when missing.
        ///
        /// Rejected (with a file and a line in @c error): @mutable, map&lt;K,V&gt;, union,
        /// bitmask, wchar/wstring, multidimensional arrays and nested sequences.
        ///
        /// @param python_output_dir  when non-empty, also write the Python projection of
        ///        the same TypeModel (docs/design/astra_rclpy.md §5): one module holding one
        ///        message class per type, "<module>.py", into this directory. The classes
        ///        are what astra_rclpy publishes and subscribes with, and each carries the
        ///        registry document of its type, so a Python process needs no compiled type.
        ///        The file name is reported in @c written as well; it is relative to
        ///        @p python_output_dir, while every other entry is relative to @p output_dir.
        /// @param python_module_name  module (and file) name of that projection; empty means
        ///        the stem of the first .idl. Must be a Python identifier.
        ///
        /// Thread safety: not thread safe (the frontend captures the process stderr while
        /// the IDL parser runs).
        GenerateIdlResult generate_idl(const std::vector<std::string>& idl_files,
                                       const std::vector<std::string>& include_dirs, const std::string& output_dir,
                                       const std::string& python_output_dir = std::string(),
                                       const std::string& python_module_name = std::string());

    } // namespace idl
} // namespace astra

#endif // ASTRA_IDL_IDL_GENERATOR_HPP_
