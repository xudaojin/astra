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
#include "astra/idl/detail/schema_hash.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <utility>

#include "astra/idl/detail/sha256.hpp"

namespace astra
{
    namespace idl
    {
        namespace
        {

            /// "file 'x.proto'" or "file 'x.proto':7" (1-based line when the descriptor
            /// still carries SourceCodeInfo; protoc strips it unless --include_source_info).
            std::string format_dependency_location(const google::protobuf::FileDescriptorProto& file,
                                                   int dependency_index)
            {
                int line = 0;
                if (file.has_source_code_info())
                {
                    for (const google::protobuf::SourceCodeInfo::Location& location :
                         file.source_code_info().location())
                    {
                        if (location.path_size() == 2 && location.path(0) == 3 &&
                            location.path(1) == dependency_index && location.span_size() > 0)
                        {
                            line = location.span(0) + 1;
                            break;
                        }
                    }
                }
                std::string text = "file '" + file.name() + "'";
                if (line > 0)
                {
                    text += ":" + std::to_string(line);
                }
                return text;
            }

            std::string join(const std::vector<std::string>& names)
            {
                std::string text;
                for (const std::string& name : names)
                {
                    if (!text.empty())
                    {
                        text += ", ";
                    }
                    text += "'" + name + "'";
                }
                return text;
            }

        } // namespace

        bool is_google_file(std::string_view file_name)
        {
            return file_name.size() >= 7 && file_name.compare(0, 7, "google/") == 0;
        }

        const google::protobuf::FileDescriptorProto* find_file(const google::protobuf::FileDescriptorSet& set,
                                                               std::string_view name)
        {
            for (const google::protobuf::FileDescriptorProto& file : set.file())
            {
                if (file.name() == name)
                {
                    return &file;
                }
            }
            return nullptr;
        }

        bool dependency_order(const google::protobuf::FileDescriptorSet& set, const std::string& file_name,
                              std::vector<std::string>* order, std::string* error)
        {
            order->clear();
            if (find_file(set, file_name) == nullptr)
            {
                *error = "file '" + file_name + "' is not in the descriptor set";
                return false;
            }

            struct ImportEdge
            {
                std::string importer;
                int index;
            };

            std::set<std::string> needed; // non-google files of the closure
            std::map<std::string, ImportEdge> imported_by; // diagnostics for a missing file
            std::set<std::string> visited;
            std::vector<std::string> pending{file_name};
            while (!pending.empty())
            {
                const std::string current = pending.back();
                pending.pop_back();
                if (!visited.insert(current).second)
                {
                    continue;
                }
                const google::protobuf::FileDescriptorProto* file = find_file(set, current);
                if (file == nullptr)
                {
                    const auto edge = imported_by.find(current);
                    const std::string prefix = edge == imported_by.end()
                        ? "file '" + current + "'"
                        : format_dependency_location(*find_file(set, edge->second.importer), edge->second.index);
                    *error = prefix + ": import '" + current +
                        "' is not in the descriptor set (run protoc with --include_imports)";
                    return false;
                }
                if (!is_google_file(current))
                {
                    needed.insert(current);
                }
                for (int i = 0; i < file->dependency_size(); ++i)
                {
                    const std::string& dependency = file->dependency(i);
                    if (visited.count(dependency) != 0)
                    {
                        continue;
                    }
                    imported_by.emplace(dependency, ImportEdge{current, i});
                    pending.push_back(dependency);
                }
            }

            // Effective non-google dependencies: a file may depend on another non-google
            // file through a google/ file (a -> google/x.proto -> b), and the payload
            // order has to honour that edge even though the google file itself is never
            // serialized.
            std::map<std::string, std::set<std::string>> effective_dependencies;
            for (const std::string& name : needed)
            {
                const google::protobuf::FileDescriptorProto* file = find_file(set, name);
                std::vector<std::string> stack;
                for (int i = 0; i < file->dependency_size(); ++i)
                {
                    stack.push_back(file->dependency(i));
                }
                std::set<std::string> reachable;
                std::set<std::string> seen;
                while (!stack.empty())
                {
                    const std::string current = stack.back();
                    stack.pop_back();
                    if (!seen.insert(current).second)
                    {
                        continue;
                    }
                    if (is_google_file(current))
                    {
                        const google::protobuf::FileDescriptorProto* google = find_file(set, current);
                        for (int i = 0; i < google->dependency_size(); ++i)
                        {
                            stack.push_back(google->dependency(i));
                        }
                    }
                    else if (current != name)
                    {
                        reachable.insert(current);
                    }
                }
                effective_dependencies.emplace(name, std::move(reachable));
            }

            std::vector<std::string> blocked(needed.begin(), needed.end()); // sorted
            std::set<std::string> emitted;
            while (!blocked.empty())
            {
                std::vector<std::string> layer;
                for (const std::string& name : blocked)
                {
                    bool ready = true;
                    for (const std::string& dependency : effective_dependencies.at(name))
                    {
                        if (emitted.count(dependency) == 0)
                        {
                            ready = false;
                            break;
                        }
                    }
                    if (ready)
                    {
                        layer.push_back(name);
                    }
                }
                if (layer.empty())
                {
                    *error = "dependency cycle among " + join(blocked) + " (file '" + file_name + "')";
                    return false;
                }
                order->insert(order->end(), layer.begin(), layer.end());
                for (const std::string& name : layer)
                {
                    emitted.insert(name);
                }
                std::vector<std::string> remaining;
                remaining.reserve(blocked.size() - layer.size());
                for (const std::string& name : blocked)
                {
                    if (emitted.count(name) == 0)
                    {
                        remaining.push_back(name);
                    }
                }
                blocked.swap(remaining);
            }
            return true;
        }

        bool compute_schema_hash(const google::protobuf::FileDescriptorSet& set, const std::string& file_name,
                                 std::string* hash, std::string* error)
        {
            hash->clear();
            std::vector<std::string> order;
            if (!dependency_order(set, file_name, &order, error))
            {
                return false;
            }
            // One set, serialized once: the framing of a repeated message makes the payload
            // unambiguous (bare concatenation is not injective), and building the set here
            // keeps protoc's own emission order out of the hash.
            google::protobuf::FileDescriptorSet canonical;
            for (const std::string& name : order)
            {
                google::protobuf::FileDescriptorProto* copy = canonical.add_file();
                *copy = *find_file(set, name);
                copy->clear_source_code_info();
            }
            std::string payload;
            if (!canonical.SerializeToString(&payload))
            {
                *error = "file '" + file_name + "': canonical descriptor set serialization failed";
                return false;
            }
            const std::string hex = sha256_hex(payload);
            hash->assign(hex, 0, kSchemaHashLength);
            return true;
        }

    } // namespace idl
} // namespace astra
