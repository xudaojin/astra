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
#include "astra/rclcpp/logging.hpp"

#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <string>

#include "astra/logging/log_record.hpp"
#include "astra/rcutils/process.hpp"
#include "astra/rcutils/time.hpp"

namespace astra
{
    namespace rclcpp
    {
        namespace detail
        {
            namespace
            {

                /// Bytes available to one formatted message, terminator included.
                constexpr std::size_t kMessageCapacity = 1024;

            } // namespace

            void log_printf(astra::logging::Logger& logger, astra::logging::Severity severity, const char* file,
                            int line, const char* format, ...)
            {
                // The filter runs before formatting, so a level that is off costs one
                // atomic read and no vsnprintf.
                if (!logger.should_log(severity))
                {
                    return;
                }

                // vsnprintf truncates instead of overflowing; the first byte is cleared and
                // the last one is forced, so the buffer is a string even when the call
                // reports an encoding error.
                char buffer[kMessageCapacity];
                buffer[0] = '\0';
                va_list arguments;
                va_start(arguments, format);
                std::vsnprintf(buffer, sizeof(buffer), format != nullptr ? format : "", arguments);
                va_end(arguments);
                buffer[kMessageCapacity - 1] = '\0';

                astra::logging::LogRecord record;
                astra_rcutils_time_point_value_t stamp = 0;
                if (astra_rcutils_system_time_now(&stamp) == ASTRA_RCUTILS_RET_OK)
                {
                    record.stamp_ns = stamp;
                }
                record.severity = severity;
                record.logger_name = logger.name();
                record.file = file != nullptr ? file : "";
                record.line = line;
                record.thread_id = astra_rcutils_get_tid();
                record.process_id = astra_rcutils_get_pid();
                record.message = buffer;
                logger.log(record);
            }

        } // namespace detail
    } // namespace rclcpp
} // namespace astra
