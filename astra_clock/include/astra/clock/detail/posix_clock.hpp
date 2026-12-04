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
#ifndef ASTRA_CLOCK_SRC_POSIX_CLOCK_HPP_
#define ASTRA_CLOCK_SRC_POSIX_CLOCK_HPP_

#include <cstdint>

namespace astra
{
    namespace clock
    {
        namespace internal
        {

            /// Reads CLOCK_REALTIME in nanoseconds since the Unix epoch.
            /// @throws std::runtime_error when the underlying astra_rcutils call fails.
            int64_t system_time_now();

            /// Reads CLOCK_MONOTONIC in nanoseconds.
            /// @throws std::runtime_error when the underlying astra_rcutils call fails.
            int64_t steady_time_now();

            /// Sleeps until reader() >= @p deadline_nanoseconds, re-reading the clock after
            /// every early wake-up (EINTR and short sleeps) so the remaining time is always
            /// recomputed from the current clock value.
            /// @throws std::runtime_error when nanosleep() fails.
            void sleep_until(int64_t (*reader)(), const char* clock_name, int64_t deadline_nanoseconds);

            /// Sleeps for @p duration_nanoseconds measured on the given clock. A
            /// non-positive duration returns immediately.
            /// @throws std::overflow_error when reader() + duration does not fit in int64.
            /// @throws std::runtime_error when reading the clock or nanosleep() fails.
            void sleep_for(int64_t (*reader)(), const char* clock_name, int64_t duration_nanoseconds);

        } // namespace internal
    } // namespace clock
} // namespace astra

#endif // ASTRA_CLOCK_SRC_POSIX_CLOCK_HPP_
