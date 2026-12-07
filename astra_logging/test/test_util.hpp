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
#ifndef ASTRA_LOGGING_TEST_UTIL_HPP_
#define ASTRA_LOGGING_TEST_UTIL_HPP_

#include <dirent.h>
#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <ostream>
#include <string>
#include <utility>
#include <vector>

#include "astra/logging/kind.hpp"
#include "astra/logging/log_record.hpp"
#include "astra/logging/sink.hpp"

namespace astra_logging_test
{

    using astra::logging::LogRecord;
    using astra::logging::Kind;

    /// Collects every record it receives; safe for concurrent producers.
    class CapturingSink : public astra::logging::Sink
    {
    public:
        void write(const LogRecord& record) override
        {
            std::lock_guard<std::mutex> lock(mutex_);
            records_.push_back(record);
        }

        void flush() override
        {
            std::lock_guard<std::mutex> lock(mutex_);
            ++flushes_;
        }

        std::vector<LogRecord> records() const
        {
            std::lock_guard<std::mutex> lock(mutex_);
            return records_;
        }

        size_t count() const
        {
            std::lock_guard<std::mutex> lock(mutex_);
            return records_.size();
        }

        int flushes() const
        {
            std::lock_guard<std::mutex> lock(mutex_);
            return flushes_;
        }

        void clear()
        {
            std::lock_guard<std::mutex> lock(mutex_);
            records_.clear();
            flushes_ = 0;
        }

    private:
        mutable std::mutex mutex_;
        std::vector<LogRecord> records_;
        int flushes_{0};
    };

    /// Blocks the first TRACE record until release() is called and records WARN and
    /// above immediately. Makes the asynchronous ring buffer deterministically full.
    class BlockingTraceSink : public astra::logging::Sink
    {
    public:
        void write(const LogRecord& record) override
        {
            std::unique_lock<std::mutex> lock(mutex_);
            if (record.kind == Kind::Trace)
            {
                blocked_entered_ = true;
                entered_cv_.notify_all();
                released_cv_.wait(lock, [this] { return released_flag_; });
                ++blocked_trace_;
                return;
            }
            warn_messages_.push_back(record.message);
        }

        void release()
        {
            std::lock_guard<std::mutex> lock(mutex_);
            released_flag_ = true;
            released_cv_.notify_all();
        }

        bool wait_until_blocked()
        {
            std::unique_lock<std::mutex> lock(mutex_);
            return entered_cv_.wait_for(lock, std::chrono::seconds(10), [this] { return blocked_entered_; });
        }

        size_t blocked_trace_count() const
        {
            std::lock_guard<std::mutex> lock(mutex_);
            return blocked_trace_;
        }

        std::vector<std::string> warn_messages() const
        {
            std::lock_guard<std::mutex> lock(mutex_);
            return warn_messages_;
        }

    private:
        mutable std::mutex mutex_;
        std::condition_variable entered_cv_;
        std::condition_variable released_cv_;
        bool blocked_entered_{false};
        bool released_flag_{false};
        size_t blocked_trace_{0};
        std::vector<std::string> warn_messages_;
    };

    /// A value whose operator<< counts insertions; proves a filtered log statement
    /// never reaches the message buffer.
    struct InsertCounter
    {
        int* insertions;
    };

    inline std::ostream& operator<<(std::ostream& stream, const InsertCounter& value)
    {
        ++(*value.insertions);
        return stream << "inserted";
    }

    /// An independent oracle for the ProgressName component: the name this test process
    /// was started under, read from the OS rather than from the module under test.
    inline std::string expected_process_name()
    {
        const char* const short_name = program_invocation_short_name;
        if (short_name != nullptr && short_name[0] != '\0')
        {
            return std::string(short_name);
        }
        char executable[4096];
        const ssize_t length = ::readlink("/proc/self/exe", executable, sizeof(executable) - 1);
        if (length <= 0)
        {
            return std::string("astra");
        }
        executable[static_cast<std::size_t>(length)] = '\0';
        const std::string path(executable);
        const std::size_t slash = path.find_last_of('/');
        return (slash == std::string::npos) ? path : path.substr(slash + 1);
    }

    inline LogRecord make_record(Kind kind, std::string message)
    {
        LogRecord record;
        record.stamp_ns = 1700000000123456789LL;
        record.kind = kind;
        record.logger_name = "unit";
        record.file = "test/unit.cc";
        record.function = "unit_function";
        record.line = 42;
        record.thread_id = 7;
        record.process_id = 9;
        record.message = std::move(message);
        return record;
    }

    inline void remove_tree(const std::string& path)
    {
        DIR* directory = ::opendir(path.c_str());
        if (directory == nullptr)
        {
            std::remove(path.c_str());
            return;
        }
        struct dirent* entry = nullptr;
        while ((entry = ::readdir(directory)) != nullptr)
        {
            const std::string name = entry->d_name;
            if (name == "." || name == "..")
            {
                continue;
            }
            const std::string child = path + "/" + name;
            struct stat info{};
            if (::lstat(child.c_str(), &info) == 0 && S_ISDIR(info.st_mode))
            {
                remove_tree(child);
            }
            else
            {
                std::remove(child.c_str());
            }
        }
        ::closedir(directory);
        ::rmdir(path.c_str());
    }

    /// A temporary directory removed recursively on destruction.
    class TempDirectory
    {
    public:
        TempDirectory()
        {
            char pattern[] = "/tmp/astra_logging_XXXXXX";
            const char* created = ::mkdtemp(pattern);
            path_ = created != nullptr ? created : "";
        }

        ~TempDirectory()
        {
            if (!path_.empty())
            {
                remove_tree(path_);
            }
        }

        TempDirectory(const TempDirectory&) = delete;
        TempDirectory& operator=(const TempDirectory&) = delete;

        const std::string& path() const { return path_; }

        std::string file(const std::string& name) const { return path_ + "/" + name; }

    private:
        std::string path_;
    };

} // namespace astra_logging_test

#endif // ASTRA_LOGGING_TEST_UTIL_HPP_
