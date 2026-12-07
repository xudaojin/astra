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
 * @date    2026-12-08
 *****************************************************************************/
#ifndef ASTRA_IDL_DETAIL_PYTHON_CODEGEN_HPP_
#define ASTRA_IDL_DETAIL_PYTHON_CODEGEN_HPP_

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

            /// Render the Python projection of @p model (docs/design/astra_rclpy.md §5):
            /// one module holding one class per type, appended to @p files as
            /// "&lt;module_name&gt;.py".
            ///
            /// The classes are the message types the astra_rclpy Node API takes
            /// (create_publisher(MessageClass, ...)), so a Python process publishes and
            /// subscribes without a compiled type. They are generated from the same
            /// TypeModel as the C++ headers, the schema tables and the type registry of
            /// docs/09-type-registry.md, and each class carries the registry document of its
            /// own type verbatim plus __astra_type_name__, so there is no second type model
            /// (the requirement of docs/design/astra_rclpy.md §5).
            ///
            /// @p module_name is the file stem and must be a Python identifier; a type whose
            /// leaf name collides with another type of the run is an error, because two
            /// Python classes cannot share one name in one module.
            ///
            /// Rejected with a locatable @p error: a leaf name collision, a by-value
            /// recursive member and a @p module_name that is not a Python identifier. An
            /// @mutable type is generated like any other -- the codec is what refuses to
            /// encode or decode it (docs/08-type-model.md §5), so the module still names it.
            bool render_python_module(const FrontendResult& model, const std::string& module_name,
                                      std::vector<RenderedIdlFile>* files, std::string* error);

        } // namespace detail
    } // namespace idl
} // namespace astra

#endif // ASTRA_IDL_DETAIL_PYTHON_CODEGEN_HPP_
