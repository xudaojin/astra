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
#ifndef ASTRA_IDL_TEST_UTIL_HPP_
#define ASTRA_IDL_TEST_UTIL_HPP_

#include <dirent.h>
#include <sys/stat.h>
#include <sys/wait.h>

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

/// Helpers shared by the astra_idl tests: temporary directories, file IO, child
/// processes (protoc / astra_gen) and the fixture paths injected by CMake.
namespace astra_idl_test
{

    inline std::string shell_quote(const std::string& text) { return "'" + text + "'"; }

    /// Directory removed recursively when the object goes out of scope.
    class TempDir
    {
    public:
        TempDir()
        {
            const std::string pattern = "/tmp/astra_idl_test_XXXXXX";
            std::vector<char> buffer(pattern.begin(), pattern.end());
            buffer.push_back('\0');
            if (::mkdtemp(buffer.data()) != nullptr)
            {
                path_ = buffer.data();
            }
        }

        ~TempDir()
        {
            if (!path_.empty())
            {
                const std::string command = "rm -rf " + shell_quote(path_);
                const int status = std::system(command.c_str());
                (void)status;
            }
        }

        TempDir(const TempDir&) = delete;
        TempDir& operator=(const TempDir&) = delete;

        const std::string& path() const { return path_; }

        /// Path of @p name inside the directory.
        std::string file(const std::string& name) const { return path_ + "/" + name; }

    private:
        std::string path_;
    };

    inline bool read_file(const std::string& path, std::string* content)
    {
        std::ifstream stream(path, std::ios::binary);
        if (!stream.is_open())
        {
            return false;
        }
        content->assign(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
        return !stream.bad();
    }

    inline bool write_file(const std::string& path, const std::string& content)
    {
        std::ofstream stream(path, std::ios::binary | std::ios::trunc);
        if (!stream.is_open())
        {
            return false;
        }
        stream.write(content.data(), static_cast<std::streamsize>(content.size()));
        stream.close();
        return static_cast<bool>(stream);
    }

    inline bool file_exists(const std::string& path)
    {
        struct stat info{};
        return ::stat(path.c_str(), &info) == 0;
    }

    /// Sorted entry names of @p path ("." and ".." excluded).
    inline std::vector<std::string> list_directory(const std::string& path)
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

    struct CommandResult
    {
        int exit_code = -1;
        std::string output;
        std::string error;
    };

    /// Run @p command through /bin/sh, capturing stdout and stderr separately.
    inline CommandResult run_command(const std::string& command)
    {
        CommandResult result;
        TempDir capture;
        const std::string out_path = capture.file("stdout");
        const std::string err_path = capture.file("stderr");
        const std::string full = command + " > " + shell_quote(out_path) + " 2> " + shell_quote(err_path);
        const int status = std::system(full.c_str());
        if (status == -1)
        {
            return result;
        }
        result.exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
        (void)read_file(out_path, &result.output);
        (void)read_file(err_path, &result.error);
        return result;
    }

#ifdef ASTRA_IDL_TEST_PROTOC
    inline std::string protoc_path() { return ASTRA_IDL_TEST_PROTOC; }
#endif

#ifdef ASTRA_IDL_TEST_PROTO_DIR
    inline std::string proto_dir() { return ASTRA_IDL_TEST_PROTO_DIR; }
#endif

#ifdef ASTRA_IDL_TEST_GOLDEN_DIR
    inline std::string golden_dir() { return ASTRA_IDL_TEST_GOLDEN_DIR; }
#endif

#ifdef ASTRA_IDL_TEST_ASTRA_GEN
    inline std::string astra_gen_path() { return ASTRA_IDL_TEST_ASTRA_GEN; }
#endif

    /// protoc --descriptor_set_out --include_imports for @p protos.
    ///
    /// @p proto_dir is the import root, @p protos are absolute paths, and
    /// @p extra_flags is appended verbatim (e.g. "--include_source_info").
    inline CommandResult make_descriptor_set(const std::string& include_root, const std::vector<std::string>& protos,
                                             const std::string& descriptor_path,
                                             const std::string& extra_flags = std::string())
    {
        std::string command = protoc_path() + " --descriptor_set_out=" + shell_quote(descriptor_path) +
            " --include_imports -I " + shell_quote(include_root) + " " + extra_flags;
        for (const std::string& proto : protos)
        {
            command += " " + shell_quote(proto);
        }
        return run_command(command);
    }

} // namespace astra_idl_test

#endif // ASTRA_IDL_TEST_UTIL_HPP_
