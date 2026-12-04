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
#ifndef ASTRA_LOGGING_LOGGER_HPP_
#define ASTRA_LOGGING_LOGGER_HPP_

#include <atomic>
#include <string>

#include "astra/logging/log_record.hpp"
#include "astra/logging/severity.hpp"

namespace astra::logging
{

    namespace detail
    {
        class LoggerRegistry;
    } // namespace detail

    /// A named filtering handle. Instances are created and owned by the registry in
    /// logging.hpp: get_logger() returns the same object for the same name, and a
    /// Logger is never destroyed, so Logger* / Logger& stay valid for the lifetime
    /// of the process.
    ///
    /// Every member is safe to call concurrently: the level is a single atomic and
    /// the name is immutable.
    ///
    /// Level semantics: a logger either overrides the global default (set_level) or
    /// inherits it, and every query reads the effective value at call time, so a
    /// later set_default_level() is visible to loggers that never overrode it.
    class Logger
    {
    public:
        /// The logger name, valid for the lifetime of the process. Never null.
        const char* name() const;

        /// Override the effective level of this logger only. @p severity is clamped
        /// into [kTrace, kFatal].
        void set_level(Severity severity);

        /// The effective level: the override when one was set, otherwise the current
        /// default level.
        Severity level() const;

        /// True when a record of @p severity passes the filter, i.e. when its numeric
        /// value is >= level().
        bool should_log(Severity severity) const;

        /// Apply the filter above and hand the record to the configured sinks.
        /// A filtered record is discarded silently (nothing is counted). Never
        /// throws: allocation failures inside a sink are that sink's business and a
        /// post-shutdown call is dropped instead of touching freed state.
        void log(const LogRecord& record) const;

    private:
        friend class detail::LoggerRegistry;

        /// Registry-only constructor: users go through get_logger().
        explicit Logger(std::string name);

        static constexpr int kInheritDefaultLevel = -1;

        std::string name_;
        std::atomic<int> level_override_;
    };

} // namespace astra::logging

#endif // ASTRA_LOGGING_LOGGER_HPP_
