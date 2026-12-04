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
#include "astra/logging/sink.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <string>
#include <utility>

#include <unistd.h>

#include "astra/logging/detail/format.hpp"
#include "astra/logging/format.hpp"
#include "astra/logging/severity.hpp"

namespace astra::logging
{
    namespace
    {

        std::string rotated_path(const std::string& path, size_t index) { return path + '.' + std::to_string(index); }

        /// Rename @p from to @p to; a missing source is success (nothing to shift).
        bool rename_if_exists(const std::string& from, const std::string& to)
        {
            if (std::rename(from.c_str(), to.c_str()) == 0)
            {
                return true;
            }
            return errno == ENOENT;
        }

    } // namespace

    Sink::~Sink() = default;

    ConsoleSink::ConsoleSink(std::FILE* stream, bool color) :
        stream_(stream != nullptr ? stream : stderr), color_(color && ::isatty(::fileno(stream_)) != 0)
    {
    }

    void ConsoleSink::write(const LogRecord& record)
    {
        const std::string line = format_record(record, color_) + "\n";
        // One fwrite per record: glibc locks the FILE for the call, so concurrent
        // producers never interleave halves of a line.
        std::fwrite(line.data(), 1, line.size(), stream_);
    }

    void ConsoleSink::flush() { std::fflush(stream_); }

    bool ConsoleSink::color_enabled() const { return color_; }

    FileSink::FileSink(std::string path, size_t max_bytes, size_t max_files) :
        path_(std::move(path)), file_(nullptr), max_bytes_(max_bytes), max_files_(max_files == 0 ? 1 : max_files),
        current_bytes_(0), rotation_failures_(0)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        open_path_locked(path_, "a");
    }

    FileSink::~FileSink()
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (file_ != nullptr)
        {
            std::fflush(file_);
            std::fclose(file_);
            file_ = nullptr;
        }
    }

    bool FileSink::open_path_locked(const std::string& path, const char* mode)
    {
        std::FILE* file = std::fopen(path.c_str(), mode);
        if (file == nullptr)
        {
            return false;
        }
        file_ = file;
        current_bytes_ = 0;
        if (std::fseek(file_, 0, SEEK_END) == 0)
        {
            const long position = std::ftell(file_);
            if (position > 0)
            {
                current_bytes_ = static_cast<size_t>(position);
            }
        }
        return true;
    }

    bool FileSink::shift_rotated_files_locked()
    {
        std::remove(rotated_path(path_, max_files_).c_str());
        for (size_t index = max_files_; index > 1; --index)
        {
            if (!rename_if_exists(rotated_path(path_, index - 1), rotated_path(path_, index)))
            {
                return false;
            }
        }
        return true;
    }

    bool FileSink::rotate_locked()
    {
        if (!shift_rotated_files_locked())
        {
            return false;
        }
        const std::string first_rotated = rotated_path(path_, 1);
        if (std::rename(path_.c_str(), first_rotated.c_str()) != 0)
        {
            return false;
        }
        // The open FILE* still refers to the renamed inode. Open the fresh current
        // file before releasing it, so that a failure can be undone and the record
        // that triggered the rotation is never lost.
        std::FILE* fresh = std::fopen(path_.c_str(), "w");
        if (fresh == nullptr)
        {
            std::rename(first_rotated.c_str(), path_.c_str());
            return false;
        }
        if (file_ != nullptr)
        {
            std::fflush(file_);
            std::fclose(file_);
        }
        file_ = fresh;
        current_bytes_ = 0;
        return true;
    }

    void FileSink::write(const LogRecord& record)
    {
        const std::string line = format_record(record, false) + "\n";
        std::lock_guard<std::mutex> lock(mutex_);
        if (file_ == nullptr && !open_path_locked(path_, "a"))
        {
            return; // no destination at all; nothing to count, nothing to write to
        }
        if (max_bytes_ > 0 && current_bytes_ > 0 && current_bytes_ + line.size() > max_bytes_)
        {
            if (!rotate_locked())
            {
                ++rotation_failures_;
            }
        }
        const size_t written = std::fwrite(line.data(), 1, line.size(), file_);
        if (written == line.size())
        {
            current_bytes_ += line.size();
        }
    }

    void FileSink::flush()
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (file_ != nullptr)
        {
            std::fflush(file_);
        }
    }

    const std::string& FileSink::path() const { return path_; }

    bool FileSink::is_open() const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return file_ != nullptr;
    }

    uint64_t FileSink::rotation_failures() const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return rotation_failures_;
    }

    OstreamSink::OstreamSink(std::ostream& stream) : stream_(stream) {}

    void OstreamSink::write(const LogRecord& record)
    {
        const std::string line = format_record(record, false) + "\n";
        std::lock_guard<std::mutex> lock(mutex_);
        stream_ << line;
    }

    void OstreamSink::flush()
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stream_.flush();
    }

} // namespace astra::logging
