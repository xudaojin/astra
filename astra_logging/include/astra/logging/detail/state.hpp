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
#ifndef ASTRA_LOGGING_SRC_STATE_HPP_
#define ASTRA_LOGGING_SRC_STATE_HPP_

#include <map>
#include <memory>
#include <mutex>
#include <string>

#include "astra/logging/log_record.hpp"
#include "astra/logging/logger.hpp"
#include "astra/logging/severity.hpp"

namespace astra::logging
{
    namespace detail
    {

        /// Process-wide logger registry. Deliberately leaked (never destroyed), so a
        /// Logger& stays valid during static destruction; see the design document.
        class LoggerRegistry
        {
        public:
            static LoggerRegistry& instance();

            /// Return the logger called @p name, creating it on first use. Loggers are
            /// never removed, which is what makes Logger::name() pointers stable.
            Logger& get_or_create(const std::string& name);

        private:
            LoggerRegistry() = default;

            std::mutex mutex_;
            std::map<std::string, std::unique_ptr<Logger>> loggers_;
        };

        /// Level inherited by loggers without an override (kWarn by default).
        Severity effective_default_level();

        /// Apply the active dispatch mode to one already filtered record.
        void dispatch(const LogRecord& record);

    } // namespace detail
} // namespace astra::logging

#endif // ASTRA_LOGGING_SRC_STATE_HPP_
