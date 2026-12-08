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
#ifndef ASTRA_IDL_DETAIL_IDL_CODEGEN_HPP_
#define ASTRA_IDL_DETAIL_IDL_CODEGEN_HPP_

#include <string>
#include <vector>

#include "astra/idl/detail/idl_frontend.hpp"

namespace astra
{
    namespace idl
    {
        namespace detail
        {

            /// One generated file: name relative to the output directory plus its bytes.
            struct RenderedIdlFile
            {
                std::string file_name;
                std::string text;
            };

            /// Header path of one type: the type's IDL name as a path, with the last
            /// segment in the snake_case spelling rosidl uses:
            /// "aos::status::msg::DeviceInfo" -> "aos/status/msg/device_info.hpp".
            std::string header_name_of(const TypeModel& type);

            /// rosidl's convert_camel_case_to_lower_case_underscore: "UInt64MultiArray" ->
            /// "u_int64_multi_array", "PointCloud2" -> "point_cloud2". It is the file name
            /// of the header ROS 2 generates for the same type, so a port keeps its include
            /// spelling (docs/08-type-model.md §3.2).
            std::string snake_case_of(const std::string& name);

            /// Schema table source of one input .idl: "aos/status.idl" -> "status_types.cc".
            std::string source_name_of(const std::string& idl_path);

            /// TypeSupportPtr bridge source of one input .idl:
            /// "aos/status.idl" -> "status_type_support.cc".
            std::string type_support_source_name_of(const std::string& idl_path);

            /// C++ type of one member (docs/08-type-model.md §3): sequence&lt;T&gt; becomes
            /// std::vector&lt;T&gt;, T[N] becomes std::array&lt;T, N&gt;, string becomes
            /// std::string and a referenced struct/enum keeps its IDL name. An @optional
            /// member is wrapped in std::optional, which is the only place the generated
            /// C++ type carries presence.
            std::string cpp_member_type(const FieldModel& field);

            /// Render every file of @p model: one header per type, then one
            /// "&lt;stem&gt;_types.cc" per input .idl. @p model must come from parse_idl()
            /// (types carry their owner index).
            ///
            /// Fails when a member references a type that this run does not generate, or
            /// when a namespace component is not a C++ identifier.
            bool render_idl_types(const FrontendResult& model, std::vector<RenderedIdlFile>* files, std::string* error);

        } // namespace detail
    } // namespace idl
} // namespace astra

#endif // ASTRA_IDL_DETAIL_IDL_CODEGEN_HPP_
