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
#include "astra/rcpputils/filesystem.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#include <cstddef>
#include <cstring>
#include <stdexcept>
#include <string>
#include <utility>

#include "astra/rcpputils/exceptions.hpp"
#include "astra/rcpputils/scope_guard.hpp"
#include "astra/rcutils/allocator.hpp"
#include "astra/rcutils/filesystem.hpp"
#include "astra/rcutils/types.hpp"

namespace astra::rcpputils
{
    namespace
    {

        constexpr std::size_t kReadBufferSize = 4096;
        constexpr int kFileMode = 0644;

        /// "<strerror text> (errno=<number>)".
        std::string errno_text(int error_number)
        {
            const char* text = std::strerror(error_number);
            return std::string(text != nullptr ? text : "unknown error") + " (errno=" + std::to_string(error_number) +
                ")";
        }

        /// Throw "<function>: <operation> failed: <errno text>".
        [[noreturn]] void throw_io_failure(const char* function, const std::string& operation, int error_number)
        {
            throw std::runtime_error(std::string(function) + ": " + operation + " failed: " + errno_text(error_number));
        }

    } // namespace

    bool path_exists(const std::string& path)
    {
        bool exists = false;
        const astra_rcutils_ret_t ret = astra_rcutils_exists(path.c_str(), &exists);
        if (ret != ASTRA_RCUTILS_RET_OK)
        {
            throw_from_rcutils_ret(ret);
        }
        return exists;
    }

    bool is_directory(const std::string& path)
    {
        bool directory = false;
        const astra_rcutils_ret_t ret = astra_rcutils_is_directory(path.c_str(), &directory);
        if (ret != ASTRA_RCUTILS_RET_OK)
        {
            throw_from_rcutils_ret(ret);
        }
        return directory;
    }

    bool is_file(const std::string& path)
    {
        bool file = false;
        const astra_rcutils_ret_t ret = astra_rcutils_is_file(path.c_str(), &file);
        if (ret != ASTRA_RCUTILS_RET_OK)
        {
            throw_from_rcutils_ret(ret);
        }
        return file;
    }

    void read_text_file(const std::string& path, std::string* out)
    {
        if (out == nullptr)
        {
            throw std::runtime_error("read_text_file: 'out' must not be null");
        }
        out->clear();

        const int descriptor = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
        if (descriptor < 0)
        {
            throw_io_failure("read_text_file", "open('" + path + "')", errno);
        }
        auto close_guard = make_scope_guard([descriptor]() { (void)::close(descriptor); });

        std::string content;
        char buffer[kReadBufferSize];
        while (true)
        {
            const ssize_t read_bytes = ::read(descriptor, buffer, sizeof(buffer));
            if (read_bytes < 0)
            {
                if (errno == EINTR)
                {
                    continue;
                }
                throw_io_failure("read_text_file", "read('" + path + "')", errno);
            }
            if (read_bytes == 0)
            {
                break;
            }
            content.append(buffer, static_cast<std::size_t>(read_bytes));
        }
        *out = std::move(content);
    }

    void write_text_file(const std::string& path, const std::string& content)
    {
        const int descriptor = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, kFileMode);
        if (descriptor < 0)
        {
            throw_io_failure("write_text_file", "open('" + path + "')", errno);
        }
        auto close_guard = make_scope_guard([descriptor]() { (void)::close(descriptor); });

        std::string::size_type offset = 0;
        while (offset < content.size())
        {
            const ssize_t written = ::write(descriptor, content.data() + offset, content.size() - offset);
            if (written < 0)
            {
                if (errno == EINTR)
                {
                    continue;
                }
                throw_io_failure("write_text_file", "write('" + path + "')", errno);
            }
            if (written == 0)
            {
                throw std::runtime_error("write_text_file: write('" + path + "') wrote 0 bytes");
            }
            offset += static_cast<std::string::size_type>(written);
        }

        // close() can be the operation that reports a write error, so it is checked
        // before the guard is dismissed; dismissing early would let the guard close
        // the descriptor a second time.
        const int close_result = ::close(descriptor);
        const int close_error = errno;
        close_guard.dismiss();
        if (close_result != 0)
        {
            throw_io_failure("write_text_file", "close('" + path + "')", close_error);
        }
    }

    std::string path_join(const std::string& left, const std::string& right)
    {
        const astra_rcutils_allocator_t allocator = astra_rcutils_get_default_allocator();
        char* joined = nullptr;
        const astra_rcutils_ret_t ret = astra_rcutils_join_path(left.c_str(), right.c_str(), &allocator, &joined);
        if (ret != ASTRA_RCUTILS_RET_OK)
        {
            throw_from_rcutils_ret(ret);
        }

        std::string result;
        try
        {
            if (joined != nullptr)
            {
                result.assign(joined);
            }
        }
        catch (...)
        {
            astra_rcutils_deallocate(joined, &allocator);
            throw;
        }
        astra_rcutils_deallocate(joined, &allocator);
        return result;
    }

} // namespace astra::rcpputils
