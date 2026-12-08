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
#ifndef ASTRA_IDL_DETAIL_FILE_IO_HPP_
#define ASTRA_IDL_DETAIL_FILE_IO_HPP_

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace astra
{
    namespace idl
    {
        namespace detail
        {

            /// Path of @p name inside @p directory; @p directory may carry a trailing slash.
            inline std::string join_path(const std::string& directory, const std::string& name)
            {
                if (directory.empty())
                {
                    return name;
                }
                const char last = directory.back();
                return (last == '/') ? directory + name : directory + "/" + name;
            }

            inline bool is_directory(const std::string& path)
            {
                struct stat info{};
                return ::stat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode);
            }

            /// Create @p path and its parents (mkdir -p); a path that already is a
            /// directory is not an error.
            inline bool make_directories(const std::string& path)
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

            /// Remove @p path and everything below it; a path that does not exist is not an
            /// error, so a caller can clear a directory a first run never created.
            ///
            /// The generator replaces the type registry of a run instead of merging into
            /// it (docs/09-type-registry.md §2), and the install rule copies that directory
            /// as it is, so a file left over from an earlier run is the one thing that would
            /// survive into an installed registry nobody generated.
            inline bool remove_tree(const std::string& path)
            {
                struct stat info{};
                if (::lstat(path.c_str(), &info) != 0)
                {
                    return errno == ENOENT;
                }
                if (!S_ISDIR(info.st_mode))
                {
                    return ::unlink(path.c_str()) == 0;
                }
                DIR* directory = ::opendir(path.c_str());
                if (directory == nullptr)
                {
                    return false;
                }
                bool removed = true;
                while (const dirent* entry = ::readdir(directory))
                {
                    const std::string name = entry->d_name;
                    if (name != "." && name != "..")
                    {
                        // Every entry is visited: one failure does not skip the rest.
                        const bool entry_removed = remove_tree(join_path(path, name));
                        removed = removed && entry_removed;
                    }
                }
                ::closedir(directory);
                return removed && ::rmdir(path.c_str()) == 0;
            }

            /// Sorted names of the entries of @p path, "." and ".." excluded; a path that
            /// cannot be read gives an empty list.
            inline std::vector<std::string> list_entries(const std::string& path)
            {
                std::vector<std::string> names;
                DIR* directory = ::opendir(path.c_str());
                if (directory == nullptr)
                {
                    return names;
                }
                while (const dirent* entry = ::readdir(directory))
                {
                    const std::string name = entry->d_name;
                    if (name != "." && name != "..")
                    {
                        names.push_back(name);
                    }
                }
                ::closedir(directory);
                std::sort(names.begin(), names.end());
                return names;
            }

            inline bool read_binary_file(const std::string& path, std::string* content, std::string* error)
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

            inline bool write_binary_file(const std::string& path, const std::string& content, std::string* error)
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

        } // namespace detail
    } // namespace idl
} // namespace astra

#endif // ASTRA_IDL_DETAIL_FILE_IO_HPP_
