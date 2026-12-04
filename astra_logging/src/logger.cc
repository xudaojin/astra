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
#include "astra/logging/logger.hpp"

#include <atomic>
#include <string>
#include <utility>

#include "astra/logging/detail/state.hpp"

namespace astra::logging
{
    namespace
    {

        int clamp_severity(Severity severity)
        {
            const int index = static_cast<int>(severity);
            if (index < static_cast<int>(Severity::Trace))
            {
                return static_cast<int>(Severity::Trace);
            }
            if (index > static_cast<int>(Severity::Fatal))
            {
                return static_cast<int>(Severity::Fatal);
            }
            return index;
        }

    } // namespace

    Logger::Logger(std::string name) : name_(std::move(name)), level_override_(kInheritDefaultLevel) {}

    const char* Logger::name() const { return name_.c_str(); }

    void Logger::set_level(Severity severity)
    {
        level_override_.store(clamp_severity(severity), std::memory_order_relaxed);
    }

    Severity Logger::level() const
    {
        const int override_value = level_override_.load(std::memory_order_relaxed);
        if (override_value != kInheritDefaultLevel)
        {
            return static_cast<Severity>(override_value);
        }
        return detail::effective_default_level();
    }

    bool Logger::should_log(Severity severity) const { return static_cast<int>(severity) >= static_cast<int>(level()); }

    void Logger::log(const LogRecord& record) const
    {
        if (!should_log(record.severity))
        {
            return;
        }
        detail::dispatch(record);
    }

} // namespace astra::logging
