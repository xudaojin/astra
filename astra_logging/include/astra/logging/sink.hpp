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
#ifndef ASTRA_LOGGING_SINK_HPP_
#define ASTRA_LOGGING_SINK_HPP_

#include <cstdint>
#include <cstdio>
#include <mutex>
#include <ostream>
#include <string>

#include "astra/logging/log_record.hpp"

namespace astra::logging
{

    /// A log destination: the only extension point of this module.
    ///
    /// write() may be called concurrently from any producer thread (synchronous
    /// mode) and from the backend thread (asynchronous mode), so every
    /// implementation must serialize its own state. write() must not throw and must
    /// not call back into astra::logging (a sink that logs would recurse).
    class Sink
    {
    public:
        virtual ~Sink();

        /// Consume one record. Never blocks on other sinks and never throws.
        virtual void write(const LogRecord& record) = 0;

        /// Push buffered bytes to the destination. The default is a no-op.
        virtual void flush() {}
    };

    /// Write to a C stdio stream (stderr by default).
    ///
    /// The construction-time TTY probe (isatty) decides whether the "[LEVEL]"
    /// field is wrapped in ANSI colours: @p color only opts in, a non-TTY stream is
    /// never colorized. Each record is emitted with a single fwrite(), so a line is
    /// never interleaved with another thread's line.
    class ConsoleSink : public Sink
    {
    public:
        explicit ConsoleSink(std::FILE* stream = stderr, bool color = true);

        void write(const LogRecord& record) override;
        void flush() override;

        /// True when this sink currently colorizes (requested and attached to a TTY).
        bool color_enabled() const;

    private:
        std::FILE* stream_;
        bool color_;
    };

    /// Write to a file, rotating by size to path.1 / path.2 / ... / path.<max_files>.
    ///
    /// Rotation happens before a write that would push the current file past
    /// @p max_bytes (a single oversized record is still written in full).
    /// @p max_bytes == 0 disables rotation; @p max_files == 0 is treated as 1.
    /// A rotation that cannot be completed never loses the record: the sink keeps
    /// appending to the current file and increments rotation_failures().
    /// The parent directory of @p path must already exist.
    class FileSink : public Sink
    {
    public:
        FileSink(std::string path, size_t max_bytes, size_t max_files);
        ~FileSink() override;

        void write(const LogRecord& record) override;
        void flush() override;

        /// The configured (non-rotated) file path.
        const std::string& path() const;

        /// True while a destination file is open; false only after an open failure
        /// that no fallback could repair (records are then dropped).
        bool is_open() const;

        /// Number of rotation attempts that failed while writing continued.
        uint64_t rotation_failures() const;

    private:
        bool open_path_locked(const std::string& path, const char* mode);
        bool shift_rotated_files_locked();
        bool rotate_locked();

        std::string path_;
        std::FILE* file_;
        size_t max_bytes_;
        size_t max_files_;
        size_t current_bytes_;
        uint64_t rotation_failures_;
        mutable std::mutex mutex_;
    };

    /// Write the canonical line into an external std::ostream.
    ///
    /// TEST ONLY. The stream is not owned and must outlive the sink; std::ostream
    /// has no thread-safety contract, so this sink serializes its own writes but
    /// still must not be shared with code that writes the same stream directly.
    /// Production destinations are ConsoleSink (stdio) and FileSink.
    class OstreamSink : public Sink
    {
    public:
        explicit OstreamSink(std::ostream& stream);

        void write(const LogRecord& record) override;
        void flush() override;

    private:
        std::ostream& stream_;
        std::mutex mutex_;
    };

} // namespace astra::logging

#endif // ASTRA_LOGGING_SINK_HPP_
