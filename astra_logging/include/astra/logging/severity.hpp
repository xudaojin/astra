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
#ifndef ASTRA_LOGGING_SEVERITY_HPP_
#define ASTRA_LOGGING_SEVERITY_HPP_

#include <string>

namespace astra::logging
{

    /// Log severity levels, ordered from least to most severe.
    ///
    /// The numeric order is the filter contract: a record is emitted when its
    /// severity is greater than or equal to the effective level of its logger.
    enum class Severity
    {
        Trace = 0,
        Debug = 1,
        Info = 2,
        Warn = 3,
        Error = 4,
        Fatal = 5,
    };

    /// Number of levels above; also the exclusive upper bound of a valid literal.
    constexpr int kSeverityCount = 6;

    /// Return the canonical upper-case name of @p severity ("TRACE" ... "FATAL").
    ///
    /// Total: a value outside [Trace, Fatal] maps to "UNKNOWN", so the function
    /// never returns null.
    const char* to_string(Severity severity);

    /// Parse a level name into @p severity. Matching is case-insensitive and
    /// accepts only the canonical names ("TRACE", "DEBUG", "INFO", "WARN",
    /// "ERROR", "FATAL").
    ///
    /// Returns false for an unknown name and for a null @p severity; the pointee is
    /// left untouched on failure.
    bool parse_severity(const std::string& text, Severity* severity);

} // namespace astra::logging

#endif // ASTRA_LOGGING_SEVERITY_HPP_
