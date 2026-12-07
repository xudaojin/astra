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

#include "astra/logging/kind.hpp"
#include "astra/logging/logger.hpp"

namespace astra::logging
{

    /// The logger ALOGT..ALOGF write to.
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
    ///
    /// The last parameter is the programmatic way to reach a named logger: no macro
    /// passes it any more (the six streaming macros are the whole user interface), but a
    /// bridge that owns one logger per backend - astra_rcl's LogSink forwarding, for
    /// instance - constructs this class directly with its own name and keeps the level
    /// filter that name carries.
    class LogStream
    {
    public:
        LogStream(Kind kind, const char* file, int line, const char* function,
                  const char* logger_name = kDefaultLoggerName);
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
        Kind kind_;
        const char* file_;
        int line_;
        const char* function_;
        bool active_;
        std::unique_ptr<std::ostringstream> stream_;
    };

} // namespace astra::logging

/// Internal: the prvalue every macro below expands to. Not for direct use.
/// __builtin_FUNCTION() is the enclosing function name for the Function Name
/// component ("" where there is none, e.g. at namespace scope).
#define ASTRA_ALOG_STREAM_(kind_value)                                                                                 \
    ::astra::logging::LogStream((kind_value), __FILE__, __LINE__, __builtin_FUNCTION())

/// Stream into the default logger ("astra") at the kind named by the suffix.
///
/// Usage: `ALOGI << "DDS " << ddd;` — the macro is an expression, so
/// `if (x) ALOGI << "a"; else ALOGW << "b";` is valid.
///
/// These six macros are the complete user-facing logging interface: exactly one name
/// per kind, no other spelling exists (a named logger is reached through
/// astra::logging::get_logger() and the LogStream class, not through a macro).
#define ALOGT ASTRA_ALOG_STREAM_(::astra::logging::Kind::Trace)
#define ALOGD ASTRA_ALOG_STREAM_(::astra::logging::Kind::Debug)
#define ALOGI ASTRA_ALOG_STREAM_(::astra::logging::Kind::Info)
#define ALOGW ASTRA_ALOG_STREAM_(::astra::logging::Kind::Warn)
#define ALOGE ASTRA_ALOG_STREAM_(::astra::logging::Kind::Error)
#define ALOGF ASTRA_ALOG_STREAM_(::astra::logging::Kind::Fatal)

#endif // ASTRA_LOGGING_ALOG_HPP_
