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
#include "astra/logging/alog.hpp"

#include <cstdint>
#include <string>

#include "astra/rcutils/process.hpp"
#include "astra/rcutils/time.hpp"

#include "astra/logging/logging.hpp"

namespace astra::logging
{

    LogStream::LogStream(Kind kind, const char* file, int line, const char* function, const char* logger_name) :
        logger_(&get_logger(logger_name != nullptr ? logger_name : kDefaultLoggerName)), kind_(kind),
        file_(file != nullptr ? file : ""), line_(line), function_(function != nullptr ? function : ""), active_(false)
    {
        // The filter runs before any operator<< so a suppressed statement never
        // formats its arguments.
        active_ = logger_->should_log(kind_);
    }

    LogStream::~LogStream()
    {
        if (!active_)
        {
            return;
        }
        LogRecord record;
        astra_rcutils_time_point_value_t stamp = 0;
        if (astra_rcutils_system_time_now(&stamp) == ASTRA_RCUTILS_RET_OK)
        {
            record.stamp_ns = stamp;
        }
        record.kind = kind_;
        record.logger_name = logger_->name();
        record.file = file_;
        record.function = function_;
        record.line = line_;
        record.thread_id = astra_rcutils_get_tid();
        record.process_id = astra_rcutils_get_pid();
        if (stream_)
        {
            record.message = stream_->str();
        }
        logger_->log(record);
    }

} // namespace astra::logging
