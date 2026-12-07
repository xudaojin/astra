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
#ifndef ASTRA_LOGGING_SRC_FORMAT_HPP_
#define ASTRA_LOGGING_SRC_FORMAT_HPP_

#include <string>

#include "astra/logging/kind.hpp"
#include "astra/logging/log_record.hpp"

namespace astra::logging
{
    namespace detail
    {

        /// ANSI SGR sequence used to colour the "[LEVEL]" token, or "" for none.
        const char* kind_ansi_color(Kind kind);

        /// "YYYY-MM-DD hh:mm:ss.sss" (local time, milliseconds) for @p stamp_ns.
        std::string format_timestamp(int64_t stamp_ns);

        /// Basename of @p path; "unknown" for null/empty.
        const char* source_basename(const char* path);

        /// The ProgressName component: the name of this process, resolved once and
        /// cached for the lifetime of the process. logging::initialize() calls it so the
        /// value is settled at start-up; a process that never initializes resolves it on
        /// its first rendered line. Never null, never empty, never destroyed.
        const char* process_name();

    } // namespace detail
} // namespace astra::logging

#endif // ASTRA_LOGGING_SRC_FORMAT_HPP_
