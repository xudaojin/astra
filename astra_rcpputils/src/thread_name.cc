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
#include "astra/rcpputils/thread_name.hpp"

#include <pthread.h>

#include <cstddef>
#include <cstring>
#include <stdexcept>
#include <string>

namespace astra::rcpputils
{
    namespace
    {

        /// Linux stores 16 bytes including the terminating NUL.
        constexpr std::size_t kMaxThreadNameBytes = 15;
        constexpr std::size_t kThreadNameBufferSize = kMaxThreadNameBytes + 1;

        /// Throw "<function>: <operation> failed: <error text> (error=<number>)".
        ///
        /// pthread_* return the error number instead of setting errno.
        [[noreturn]] void throw_pthread_failure(const char* function, const std::string& operation, int error_number)
        {
            const char* text = std::strerror(error_number);
            throw std::runtime_error(std::string(function) + ": " + operation +
                                     " failed: " + (text != nullptr ? text : "unknown error") +
                                     " (error=" + std::to_string(error_number) + ")");
        }

    } // namespace

    void set_thread_name(const std::string& name)
    {
        if (name.empty())
        {
            throw std::invalid_argument("set_thread_name: 'name' must not be empty");
        }
        const std::string truncated = name.substr(0, kMaxThreadNameBytes);
        const int result = ::pthread_setname_np(::pthread_self(), truncated.c_str());
        if (result != 0)
        {
            throw_pthread_failure("set_thread_name", "pthread_setname_np('" + truncated + "')", result);
        }
    }

    std::string get_thread_name()
    {
        char buffer[kThreadNameBufferSize] = {};
        const int result = ::pthread_getname_np(::pthread_self(), buffer, sizeof(buffer));
        if (result != 0)
        {
            throw_pthread_failure("get_thread_name", "pthread_getname_np", result);
        }
        return std::string(buffer);
    }

} // namespace astra::rcpputils
