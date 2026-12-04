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
#include "astra/rcutils/error_handling.hpp"

#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace
{

    constexpr size_t kErrorMessageCapacity = 1024;
    constexpr int32_t kErrorStateVersion = 1;

    struct ErrorStorage
    {
        astra_rcutils_error_state_t state;
        char buffer[kErrorMessageCapacity];
        astra_rcutils_ret_t success_ret;
        bool initialized;
    };

    thread_local ErrorStorage g_error_storage = {{0, nullptr, 0}, {}, ASTRA_RCUTILS_RET_OK, false};

    void ensure_initialized()
    {
        if (g_error_storage.initialized)
        {
            return;
        }
        g_error_storage.state.version = kErrorStateVersion;
        g_error_storage.state.message = nullptr;
        g_error_storage.state.message_capacity = 0;
        g_error_storage.success_ret = ASTRA_RCUTILS_RET_OK;
        g_error_storage.initialized = true;
    }

    void clear_state()
    {
        g_error_storage.state.version = kErrorStateVersion;
        g_error_storage.state.message = nullptr;
        g_error_storage.state.message_capacity = 0;
    }

    /// Format the message into the thread-local buffer, optionally prefixed by
    /// "<file basename>:<line>: ". The result is always null-terminated and at most
    /// kErrorMessageCapacity - 1 bytes long.
    void store_message(const char* file, size_t line, const char* format, va_list args)
    {
        size_t offset = 0;
        if (file != nullptr)
        {
            const char* basename = std::strrchr(file, '/');
            basename = (basename != nullptr) ? basename + 1 : file;
            const int prefix_length =
                std::snprintf(g_error_storage.buffer, kErrorMessageCapacity, "%s:%zu: ", basename, line);
            if (prefix_length > 0)
            {
                offset = static_cast<size_t>(prefix_length);
                if (offset >= kErrorMessageCapacity)
                {
                    offset = kErrorMessageCapacity - 1;
                }
            }
        }
        if (format == nullptr)
        {
            std::snprintf(g_error_storage.buffer + offset, kErrorMessageCapacity - offset, "null format string");
        }
        else
        {
            std::vsnprintf(g_error_storage.buffer + offset, kErrorMessageCapacity - offset, format, args);
        }
        g_error_storage.buffer[kErrorMessageCapacity - 1] = '\0';
        g_error_storage.state.version = kErrorStateVersion;
        g_error_storage.state.message = g_error_storage.buffer;
        g_error_storage.state.message_capacity = kErrorMessageCapacity;
    }

    const char* const kRetStrings[] = {
        "ASTRA_RCUTILS_RET_OK",
        "ASTRA_RCUTILS_RET_ERROR",
        "ASTRA_RCUTILS_RET_INVALID_ARGUMENT",
        "ASTRA_RCUTILS_RET_BAD_ALLOC",
        "ASTRA_RCUTILS_RET_UNSUPPORTED",
        "ASTRA_RCUTILS_RET_NULL_ARGUMENT",
        "ASTRA_RCUTILS_RET_BUFFER_TOO_SMALL",
        "ASTRA_RCUTILS_RET_NOT_FOUND",
        "ASTRA_RCUTILS_RET_ALREADY_EXISTS",
        "ASTRA_RCUTILS_RET_INVALID_STATE",
        "ASTRA_RCUTILS_RET_TIMEOUT",
        "ASTRA_RCUTILS_RET_INTERNAL_ERROR",
    };

    static_assert(sizeof(kRetStrings) / sizeof(kRetStrings[0]) == static_cast<size_t>(ASTRA_RCUTILS_RET_COUNT),
                  "the return-code string table must cover every astra_rcutils_ret_t value");

} // namespace

extern "C" {

void astra_rcutils_initialize_error_handling(astra_rcutils_ret_t success_ret)
{
    ensure_initialized();
    clear_state();
    g_error_storage.success_ret = success_ret;
}

void astra_rcutils_set_error_state(const char* format, ...)
{
    ensure_initialized();
    va_list args;
    va_start(args, format);
    store_message(nullptr, 0, format, args);
    va_end(args);
}

void astra_rcutils_set_error_state_with_ret(astra_rcutils_ret_t ret, const char* file, size_t line, const char* format,
                                            ...)
{
    ensure_initialized();
    if (ret == g_error_storage.success_ret)
    {
        clear_state();
        return;
    }
    va_list args;
    va_start(args, format);
    store_message(file, line, format, args);
    va_end(args);
}

const astra_rcutils_error_state_t* astra_rcutils_get_error_state(void)
{
    ensure_initialized();
    return &g_error_storage.state;
}

void astra_rcutils_reset_error_state(void)
{
    ensure_initialized();
    clear_state();
}

const char* astra_rcutils_ret_to_string(astra_rcutils_ret_t ret)
{
    if (ret < ASTRA_RCUTILS_RET_OK || ret >= ASTRA_RCUTILS_RET_COUNT)
    {
        return "ASTRA_RCUTILS_RET_UNKNOWN";
    }
    return kRetStrings[static_cast<size_t>(ret)];
}

} // extern "C"
