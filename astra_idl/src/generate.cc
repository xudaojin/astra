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
#include "astra/idl/generator.hpp"

#include <sys/stat.h>

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "astra/idl/detail/codegen.hpp"
#include "astra/idl/detail/schema_hash.hpp"

namespace astra
{
    namespace idl
    {
        namespace
        {

            bool read_binary_file(const std::string& path, std::string* content, std::string* error)
            {
                std::ifstream stream(path, std::ios::binary);
                if (!stream.is_open())
                {
                    *error = "cannot open '" + path + "': " + std::strerror(errno);
                    return false;
                }
                content->assign(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
                if (stream.bad())
                {
                    *error = "failed while reading '" + path + "'";
                    return false;
                }
                return true;
            }

            bool write_binary_file(const std::string& path, const std::string& content, std::string* error)
            {
                std::ofstream stream(path, std::ios::binary | std::ios::trunc);
                if (!stream.is_open())
                {
                    *error = "cannot create '" + path + "': " + std::strerror(errno);
                    return false;
                }
                stream.write(content.data(), static_cast<std::streamsize>(content.size()));
                stream.close();
                if (!stream)
                {
                    *error = "failed while writing '" + path + "'";
                    return false;
                }
                return true;
            }

            std::string join_path(const std::string& directory, const std::string& name)
            {
                if (directory.empty())
                {
                    return name;
                }
                const char last = directory.back();
                return (last == '/') ? directory + name : directory + "/" + name;
            }

            bool is_directory(const std::string& path)
            {
                struct stat info{};
                return ::stat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode);
            }

            /// Create @p path and its parents (mkdir -p); a path that already is a
            /// directory is not an error.
            bool make_directories(const std::string& path)
            {
                if (path.empty())
                {
                    return false;
                }
                if (is_directory(path))
                {
                    return true;
                }
                const std::size_t slash = path.find_last_of('/');
                if (slash != std::string::npos && slash != 0)
                {
                    const std::string parent = path.substr(0, slash);
                    if (!is_directory(parent) && !make_directories(parent))
                    {
                        return false;
                    }
                }
                if (::mkdir(path.c_str(), 0777) == 0)
                {
                    return true;
                }
                return errno == EEXIST && is_directory(path);
            }

        } // namespace

        GenerateResult generate(const std::string& descriptor_path, const std::string& output_dir)
        {
            GenerateResult result;
            if (descriptor_path.empty())
            {
                result.error = "descriptor set path is empty";
                return result;
            }
            if (output_dir.empty())
            {
                result.error = "output directory is empty";
                return result;
            }

            std::string bytes;
            if (!read_binary_file(descriptor_path, &bytes, &result.error))
            {
                return result;
            }
            google::protobuf::FileDescriptorSet set;
            if (!set.ParseFromString(bytes))
            {
                result.error = "cannot parse '" + descriptor_path +
                    "' as google.protobuf.FileDescriptorSet (expected the output of "
                    "protoc --descriptor_set_out)";
                return result;
            }

            // Deterministic input order: every non google/ file, sorted by name.
            std::vector<const google::protobuf::FileDescriptorProto*> targets;
            std::set<std::string> names;
            for (const google::protobuf::FileDescriptorProto& file : set.file())
            {
                if (is_google_file(file.name()))
                {
                    continue;
                }
                if (!names.insert(file.name()).second)
                {
                    result.error = "file '" + file.name() + "' appears twice in the descriptor set";
                    return result;
                }
                targets.push_back(&file);
            }
            std::sort(targets.begin(), targets.end(),
                      [](const google::protobuf::FileDescriptorProto* left,
                         const google::protobuf::FileDescriptorProto* right) { return left->name() < right->name(); });

            // Two protos with the same basename would overwrite each other's output.
            std::map<std::string, std::string> stem_owner;
            for (const google::protobuf::FileDescriptorProto* file : targets)
            {
                const std::string stem = proto_stem(file->name());
                const auto inserted = stem_owner.emplace(stem, file->name());
                if (!inserted.second)
                {
                    result.error = "files '" + inserted.first->second + "' and '" + file->name() + "' both generate '" +
                        stem + ".astra.*'";
                    return result;
                }
            }

            if (!make_directories(output_dir))
            {
                result.error = "cannot create output directory '" + output_dir + "': " + std::strerror(errno);
                return result;
            }

            for (const google::protobuf::FileDescriptorProto* file : targets)
            {
                std::string hash;
                if (!compute_schema_hash(set, file->name(), &hash, &result.error))
                {
                    return result;
                }
                RenderedFile rendered;
                std::string skip_reason;
                if (!render_file(*file, hash, &rendered, &skip_reason, &result.error))
                {
                    if (!result.error.empty())
                    {
                        return result;
                    }
                    result.skipped.push_back(SkippedFile{file->name(), skip_reason});
                    continue;
                }
                const std::string header_path = join_path(output_dir, rendered.header_name);
                if (!write_binary_file(header_path, rendered.header_text, &result.error))
                {
                    return result;
                }
                result.written.push_back(rendered.header_name);
                const std::string source_path = join_path(output_dir, rendered.source_name);
                if (!write_binary_file(source_path, rendered.source_text, &result.error))
                {
                    return result;
                }
                result.written.push_back(rendered.source_name);
            }
            return result;
        }

    } // namespace idl
} // namespace astra
