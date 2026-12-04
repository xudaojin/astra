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
#ifndef ASTRA_RCLCPP_LOGGING_HPP_
#define ASTRA_RCLCPP_LOGGING_HPP_

/// printf-style logging through an explicit logger, on top of astra_logging
/// (`docs/design/astra_rclcpp.md` §3.7).
///
/// ```cpp
/// ASTRA_INFO(node->get_logger(), "Publish: '%s' (%zu)", text.c_str(), count);
/// ```
///
/// Two families coexist by design: astra_logging's streaming macros (`ALOGI << "x";`,
/// default logger) and these printf macros (`ASTRA_INFO(logger, "...", args)`), which
/// take the logger explicitly. Different names, so a translation unit can use both.
///
/// A record carries the severity, __FILE__, __LINE__, the thread id and the process
/// id; the message itself is rendered into a fixed 1024-byte buffer, so an over-long
/// argument is truncated instead of growing an allocation. Arguments follow printf
/// rules: a std::string is passed as value.c_str(), a std::size_t as %zu.

#include "astra/logging/format.hpp"
#include "astra/logging/logger.hpp"
#include "astra/logging/severity.hpp"

#if defined(__GNUC__) || defined(__clang__)
/// Check a call's format string against its arguments at compile time.
#define ASTRA_RCLCPP_PRINTF_FORMAT_(format_index, arguments_index)                                                     \
    __attribute__((format(printf, format_index, arguments_index)))
#else
#define ASTRA_RCLCPP_PRINTF_FORMAT_(format_index, arguments_index)
#endif

namespace astra
{
    namespace rclcpp
    {
        namespace detail
        {

            /// Render one printf-style message and hand it to @p logger as one record.
            ///
            /// The level filter of @p logger runs first, so a suppressed statement formats
            /// nothing. Not meant to be called directly: use the ASTRA_* macros below.
            void log_printf(astra::logging::Logger& logger, astra::logging::Severity severity, const char* file,
                            int line, const char* format, ...) ASTRA_RCLCPP_PRINTF_FORMAT_(5, 6);

        } // namespace detail
    } // namespace rclcpp
} // namespace astra

/// Internal: the call every public macro below expands to.
#define ASTRA_RCLCPP_LOG_PRINTF_(severity_value, logger_value, ...)                                                    \
    ::astra::rclcpp::detail::log_printf((logger_value), (severity_value), __FILE__, __LINE__, __VA_ARGS__)

/// Log through @p logger at TRACE with a printf-style format.
#define ASTRA_TRACE(logger, ...) ASTRA_RCLCPP_LOG_PRINTF_(::astra::logging::Severity::Trace, logger, __VA_ARGS__)

/// Log through @p logger at DEBUG with a printf-style format.
#define ASTRA_DEBUG(logger, ...) ASTRA_RCLCPP_LOG_PRINTF_(::astra::logging::Severity::Debug, logger, __VA_ARGS__)

/// Log through @p logger at INFO with a printf-style format.
#define ASTRA_INFO(logger, ...) ASTRA_RCLCPP_LOG_PRINTF_(::astra::logging::Severity::Info, logger, __VA_ARGS__)

/// Log through @p logger at WARN with a printf-style format.
#define ASTRA_WARN(logger, ...) ASTRA_RCLCPP_LOG_PRINTF_(::astra::logging::Severity::Warn, logger, __VA_ARGS__)

/// Log through @p logger at ERROR with a printf-style format.
#define ASTRA_ERROR(logger, ...) ASTRA_RCLCPP_LOG_PRINTF_(::astra::logging::Severity::Error, logger, __VA_ARGS__)

/// Log through @p logger at FATAL with a printf-style format.
#define ASTRA_FATAL(logger, ...) ASTRA_RCLCPP_LOG_PRINTF_(::astra::logging::Severity::Fatal, logger, __VA_ARGS__)

#endif // ASTRA_RCLCPP_LOGGING_HPP_
