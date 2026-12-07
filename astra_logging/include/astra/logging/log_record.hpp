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
#ifndef ASTRA_LOGGING_LOG_RECORD_HPP_
#define ASTRA_LOGGING_LOG_RECORD_HPP_

#include <cstdint>
#include <string>

#include "astra/logging/kind.hpp"

namespace astra::logging
{

    /// One fully materialized log entry, the unit of work handed to a Sink.
    ///
    /// Invariants:
    /// - @c stamp_ns is CLOCK_REALTIME in nanoseconds, filled from
    ///   astra_rcutils_system_time_now(); 0 means "no timestamp available".
    /// - @c logger_name points at the name owned by the Logger that produced the
    ///   record, and @c file / @c function at a string literal; all three stay valid
    ///   for the lifetime of the process (loggers are never destroyed). Only
    ///   @c message is owned by the record itself.
    /// - @c thread_id / @c process_id come from astra_rcutils_get_tid() and
    ///   astra_rcutils_get_pid().
    /// - @c file is a full path or a basename; the formatter renders its basename.
    /// - @c kind defaults to the zero value (Kind::Trace), which is also the default
    ///   filter level of a process; every producer sets it explicitly.
    struct LogRecord
    {
        int64_t stamp_ns = 0;
        Kind kind = Kind::Trace;
        const char* logger_name = "";
        const char* file = "";
        const char* function = "";
        int line = 0;
        int32_t thread_id = 0;
        int32_t process_id = 0;
        std::string message;
    };

} // namespace astra::logging

#endif // ASTRA_LOGGING_LOG_RECORD_HPP_
