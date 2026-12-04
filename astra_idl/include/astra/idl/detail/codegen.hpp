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
#ifndef ASTRA_IDL_CODEGEN_HPP_
#define ASTRA_IDL_CODEGEN_HPP_

#include <string>
#include <string_view>
#include <vector>

#include <google/protobuf/descriptor.pb.h>

namespace astra
{
    namespace idl
    {

        /// The two files generated for one .proto file.
        struct RenderedFile
        {
            std::string header_name; // "<stem>.astra.hpp"
            std::string header_text;
            std::string source_name; // "<stem>.astra.cc"
            std::string source_text;
        };

        /// "astra/msg/v1/vehicle_state.proto" -> "vehicle_state" (file name without
        /// directories and without the extension).
        std::string proto_stem(std::string_view file_name);

        /// Include guard for the generated header of @p stem ("vehicle_state" ->
        /// "VEHICLE_STATE_ASTRA_HPP_").
        std::string header_guard(std::string_view stem);

        /// Symbol prefix of one message: the fully qualified protobuf name with every
        /// '.' replaced by '_' ("astra.msg.v1.VehicleState" ->
        /// "astra_msg_v1_VehicleState").
        std::string message_symbol(std::string_view full_name);

        /// C++ name of one message ("::astra::msg::v1::VehicleState").
        std::string cpp_type_name(std::string_view full_name);

        /// C++ name of a message relative to its package ("VehicleState::Wheel"); the
        /// form the generated ADL hook takes as its parameter type.
        std::string cpp_relative_type_name(std::string_view relative_name);

        /// Fully qualified names of every message in @p file, in declaration order
        /// (a nested message directly follows its parent).
        ///
        /// Fails when a package component or a message name cannot become a C++
        /// identifier; @p error then points at the file and, when the descriptor still
        /// carries SourceCodeInfo, at the line.
        bool message_full_names(const google::protobuf::FileDescriptorProto& file, std::vector<std::string>* full_names,
                                std::string* error);

        /// Render the generated header/source pair for @p file.
        ///
        /// Returns false with @p skip_reason set when @p file defines no message (the
        /// caller writes nothing, docs/02 "no runtime cost for enum/service only
        /// files"), and false with @p error set on an invalid descriptor.
        bool render_file(const google::protobuf::FileDescriptorProto& file, std::string_view schema_hash,
                         RenderedFile* rendered, std::string* skip_reason, std::string* error);

    } // namespace idl
} // namespace astra

#endif // ASTRA_IDL_CODEGEN_HPP_
