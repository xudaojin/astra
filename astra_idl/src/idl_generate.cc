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
#include "astra/idl/idl_generator.hpp"

#include <cerrno>
#include <cstring>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "astra/idl/detail/file_io.hpp"
#include "astra/idl/detail/idl_codegen.hpp"
#include "astra/idl/detail/idl_frontend.hpp"
#include "astra/idl/detail/python_codegen.hpp"
#include "astra/idl/detail/type_registry.hpp"

namespace astra
{
    namespace idl
    {

        namespace
        {

            /// "aos/status.idl" -> "status": the default module name of the Python projection.
            std::string stem_of(const std::string& path)
            {
                const std::size_t slash = path.find_last_of('/');
                std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
                const std::size_t dot = name.find_last_of('.');
                return (dot == std::string::npos || dot == 0) ? name : name.substr(0, dot);
            }

        } // namespace

        GenerateIdlResult generate_idl(const std::vector<std::string>& idl_files,
                                       const std::vector<std::string>& include_dirs, const std::string& output_dir,
                                       const std::string& python_output_dir, const std::string& python_module_name)
        {
            GenerateIdlResult result;
            if (idl_files.empty())
            {
                result.error = "no .idl input";
                return result;
            }

            const detail::FrontendResult model = detail::parse_idl(idl_files, include_dirs);
            if (!model.ok())
            {
                result.error = model.error;
                return result;
            }

            // Two inputs with the same stem would overwrite each other's schema table.
            std::map<std::string, std::string> source_owner;
            for (const std::string& input : model.inputs)
            {
                const std::string name = detail::source_name_of(input);
                const auto inserted = source_owner.emplace(name, input);
                if (!inserted.second)
                {
                    result.error =
                        "inputs '" + inserted.first->second + "' and '" + input + "' both generate '" + name + "'";
                    return result;
                }
            }

            std::vector<detail::RenderedIdlFile> files;
            if (!detail::render_idl_types(model, &files, &result.error))
            {
                return result;
            }
            // The second projection of the same TypeModel (docs/09-type-registry.md): the
            // JSON registry a tool decodes from, written by this run so the C++ types, the
            // schema tables and the JSON can never describe two different models.
            if (!detail::render_type_registry(model, &files, &result.error))
            {
                return result;
            }
            // The third projection of the same TypeModel (docs/design/astra_rclpy.md §5):
            // the Python message classes astra_rclpy publishes and subscribes with.
            std::vector<detail::RenderedIdlFile> python_files;
            if (!python_output_dir.empty())
            {
                const std::string module =
                    python_module_name.empty() ? stem_of(model.inputs.front()) : python_module_name;
                if (!detail::render_python_module(model, module, &python_files, &result.error))
                {
                    return result;
                }
            }
            if (!detail::make_directories(output_dir))
            {
                result.error = "cannot create output directory '" + output_dir + "': " + std::strerror(errno);
                return result;
            }
            // The registry directory is *replaced*, not merged into: the types this run
            // declares are its whole content (docs/09-type-registry.md §2). A JSON file an
            // earlier run wrote -- a type that .idl no longer declares, or one the package
            // boundary gave to another package -- must not survive into the install tree,
            // which copies this directory as it is.
            const std::string registry_dir = detail::join_path(output_dir, detail::kTypeRegistryRoot);
            if (!detail::remove_tree(registry_dir))
            {
                result.error = "cannot clear the type registry directory '" + registry_dir + "'";
                return result;
            }

            for (const detail::RenderedIdlFile& file : files)
            {
                // Registry files live one directory deeper ("types/<stem>/<type>.json"),
                // and no other output carries a directory component.
                const std::size_t slash = file.file_name.find_last_of('/');
                if (slash != std::string::npos &&
                    !detail::make_directories(detail::join_path(output_dir, file.file_name.substr(0, slash))))
                {
                    result.error = "cannot create output directory for '" + file.file_name + "': " +
                        std::strerror(errno);
                    return result;
                }
                if (!detail::write_binary_file(detail::join_path(output_dir, file.file_name), file.text,
                                               &result.error))
                {
                    return result;
                }
                result.written.push_back(file.file_name);
            }
            if (!python_files.empty())
            {
                if (!detail::make_directories(python_output_dir))
                {
                    result.error = "cannot create the Python output directory '" + python_output_dir +
                        "': " + std::strerror(errno);
                    return result;
                }
                for (const detail::RenderedIdlFile& file : python_files)
                {
                    if (!detail::write_binary_file(detail::join_path(python_output_dir, file.file_name), file.text,
                                                   &result.error))
                    {
                        return result;
                    }
                    result.written.push_back(file.file_name);
                }
            }
            for (const detail::TypeModel& type : model.types)
            {
                result.type_names.push_back(type.full_name);
            }
            return result;
        }

    } // namespace idl
} // namespace astra
