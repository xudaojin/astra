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
#include "astra/clock/detail/posix_clock.hpp"

#include <cerrno>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <stdexcept>
#include <string>

#include "astra/rcutils/error_handling.hpp"
#include "astra/rcutils/time.hpp"

namespace astra
{
    namespace clock
    {
        namespace internal
        {
            namespace
            {

                constexpr int64_t kNanosecondsPerSecond = 1000000000;

                [[noreturn]] void throw_clock_error()
                {
                    const astra_rcutils_error_state_t* state = astra_rcutils_get_error_state();
                    const char* message = (state->message != nullptr) ? state->message : "clock_gettime failed";
                    throw std::runtime_error(std::string("astra_clock: ") + message);
                }

                // Template argument deduction keeps the exact rcutils function pointer type, so
                // no C/C++ language-linkage conversion happens here.
                template <typename Reader>
                int64_t read_clock(Reader reader)
                {
                    astra_rcutils_time_point_value_t nanoseconds = 0;
                    if (reader(&nanoseconds) != ASTRA_RCUTILS_RET_OK)
                    {
                        throw_clock_error();
                    }
                    return nanoseconds;
                }

            } // namespace

            int64_t system_time_now() { return read_clock(astra_rcutils_system_time_now); }

            int64_t steady_time_now() { return read_clock(astra_rcutils_steady_time_now); }

            void sleep_until(int64_t (*reader)(), const char* clock_name, int64_t deadline_nanoseconds)
            {
                for (;;)
                {
                    const int64_t now = reader();
                    if (now >= deadline_nanoseconds)
                    {
                        return;
                    }
                    // now < deadline, so the subtraction cannot overflow.
                    const int64_t remaining = deadline_nanoseconds - now;
                    struct timespec request;
                    request.tv_sec = static_cast<time_t>(remaining / kNanosecondsPerSecond);
                    request.tv_nsec = static_cast<long>(remaining % kNanosecondsPerSecond);
                    if (::nanosleep(&request, nullptr) == 0)
                    {
                        // nanosleep() may return early; the clock is re-read instead of trusting
                        // the request, which also handles a wall clock adjustment while sleeping.
                        continue;
                    }
                    if (errno == EINTR)
                    {
                        continue;
                    }
                    const int saved_errno = errno;
                    throw std::runtime_error(std::string("astra_clock: nanosleep(") + clock_name +
                                             ") failed: " + std::strerror(saved_errno));
                }
            }

            void sleep_for(int64_t (*reader)(), const char* clock_name, int64_t duration_nanoseconds)
            {
                if (duration_nanoseconds <= 0)
                {
                    return;
                }
                int64_t deadline = 0;
                if (__builtin_add_overflow(reader(), duration_nanoseconds, &deadline))
                {
                    throw std::overflow_error(std::string("astra_clock: sleep_for(") + clock_name +
                                              "): deadline does not fit in int64 nanoseconds");
                }
                sleep_until(reader, clock_name, deadline);
            }

        } // namespace internal
    } // namespace clock
} // namespace astra
