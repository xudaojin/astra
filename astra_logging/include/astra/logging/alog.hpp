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
#ifndef ASTRA_LOGGING_ALOG_HPP_
#define ASTRA_LOGGING_ALOG_HPP_

#include <memory>
#include <sstream>

#include "astra/logging/logger.hpp"
#include "astra/logging/severity.hpp"

namespace astra::logging
{

    /// Logger used by ALOGT..ALOGF: the streaming macros without an explicit name.
    inline constexpr const char* kDefaultLoggerName = "astra";

    /// The temporary a streaming macro expands to.
    ///
    /// The level filter is evaluated in the constructor, so a filtered statement
    /// never inserts anything: no argument reaches the message buffer and no
    /// operator<< of the user's types is called. The record is assembled and
    /// dispatched from the destructor, which runs at the end of the full expression
    /// (`ALOGI << a << b;`). Not copyable and not movable: it is always used as a
    /// prvalue temporary, and C++17 guaranteed elision needs neither.
    ///
    /// Thread safety: one object per log statement, never shared between threads.
    class LogStream
    {
    public:
        LogStream(Severity severity, const char* file, int line, const char* logger_name = kDefaultLoggerName);
        ~LogStream();

        LogStream(const LogStream&) = delete;
        LogStream& operator=(const LogStream&) = delete;

        /// Append @p value to the message. A no-op for a filtered statement, which is
        /// why the buffer is only allocated once something is really inserted.
        template <typename T>
        LogStream& operator<<(const T& value)
        {
            if (active_)
            {
                if (!stream_)
                {
                    stream_.reset(new std::ostringstream());
                }
                *stream_ << value;
            }
            return *this;
        }

    private:
        Logger* logger_;
        Severity severity_;
        const char* file_;
        int line_;
        bool active_;
        std::unique_ptr<std::ostringstream> stream_;
    };

} // namespace astra::logging

/// Internal: the prvalue every macro below expands to. Not for direct use.
#define ASTRA_ALOG_STREAM_(severity_value, logger_name_value)                                                          \
    ::astra::logging::LogStream((severity_value), __FILE__, __LINE__, (logger_name_value))

/// Stream into the default logger ("astra") at the level named by the suffix.
///
/// Usage: `ALOGI << "DDS " << ddd;` — the macro is an expression, so
/// `if (x) ALOGI << "a"; else ALOGW << "b";` is valid.
#define ALOGT ASTRA_ALOG_STREAM_(::astra::logging::Severity::Trace, ::astra::logging::kDefaultLoggerName)
#define ALOGD ASTRA_ALOG_STREAM_(::astra::logging::Severity::Debug, ::astra::logging::kDefaultLoggerName)
#define ALOGI ASTRA_ALOG_STREAM_(::astra::logging::Severity::Info, ::astra::logging::kDefaultLoggerName)
#define ALOGW ASTRA_ALOG_STREAM_(::astra::logging::Severity::Warn, ::astra::logging::kDefaultLoggerName)
#define ALOGE ASTRA_ALOG_STREAM_(::astra::logging::Severity::Error, ::astra::logging::kDefaultLoggerName)
#define ALOGF ASTRA_ALOG_STREAM_(::astra::logging::Severity::Fatal, ::astra::logging::kDefaultLoggerName)

/// Stream into logger @p logger_name at @p severity, e.g.
/// `ALOG_NAMED("dds", ::astra::logging::Severity::Error) << "timeout";`
#define ALOG_NAMED(logger_name, severity) ASTRA_ALOG_STREAM_((severity), (logger_name))

#endif // ASTRA_LOGGING_ALOG_HPP_
