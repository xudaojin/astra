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
#include "astra/rcutils/string.hpp"

#include <cstdarg>
#include <cstdio>
#include <cstring>

#include "astra/rcutils/error_handling.hpp"

namespace
{

    void set_out_null(char** out)
    {
        if (out != nullptr)
        {
            *out = nullptr;
        }
    }

    char* allocate_copy(const char* source, size_t length, const astra_rcutils_allocator_t* allocator)
    {
        char* copy = static_cast<char*>(astra_rcutils_allocate(length + 1, allocator));
        if (copy == nullptr)
        {
            return nullptr;
        }
        if (length > 0)
        {
            std::memcpy(copy, source, length);
        }
        copy[length] = '\0';
        return copy;
    }

} // namespace

extern "C" {

astra_rcutils_ret_t astra_rcutils_strdup(const char* string, const astra_rcutils_allocator_t* allocator, char** out)
{
    set_out_null(out);
    if (string == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_NULL_ARGUMENT,
                                           "astra_rcutils_strdup: 'string' must not be null");
    }
    if (allocator == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_NULL_ARGUMENT,
                                           "astra_rcutils_strdup: 'allocator' must not be null");
    }
    if (out == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_NULL_ARGUMENT,
                                           "astra_rcutils_strdup: 'out' must not be null");
    }
    if (!astra_rcutils_allocator_is_valid(allocator))
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_INVALID_ARGUMENT,
                                           "astra_rcutils_strdup: allocator must provide all four callbacks");
    }
    char* copy = allocate_copy(string, std::strlen(string), allocator);
    if (copy == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(
            ASTRA_RCUTILS_RET_BAD_ALLOC, "astra_rcutils_strdup: failed to allocate %zu bytes", std::strlen(string) + 1);
    }
    *out = copy;
    return ASTRA_RCUTILS_RET_OK;
}

astra_rcutils_ret_t astra_rcutils_strndup(const char* string, size_t n, const astra_rcutils_allocator_t* allocator,
                                          char** out)
{
    set_out_null(out);
    if (string == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_NULL_ARGUMENT,
                                           "astra_rcutils_strndup: 'string' must not be null");
    }
    if (allocator == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_NULL_ARGUMENT,
                                           "astra_rcutils_strndup: 'allocator' must not be null");
    }
    if (out == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_NULL_ARGUMENT,
                                           "astra_rcutils_strndup: 'out' must not be null");
    }
    if (!astra_rcutils_allocator_is_valid(allocator))
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_INVALID_ARGUMENT,
                                           "astra_rcutils_strndup: allocator must provide all four callbacks");
    }
    const size_t length = ::strnlen(string, n);
    char* copy = allocate_copy(string, length, allocator);
    if (copy == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_BAD_ALLOC,
                                           "astra_rcutils_strndup: failed to allocate %zu bytes", length + 1);
    }
    *out = copy;
    return ASTRA_RCUTILS_RET_OK;
}

astra_rcutils_ret_t astra_rcutils_snprintf(char* buffer, size_t buffer_size, const char* format, ...)
{
    if (buffer == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_NULL_ARGUMENT,
                                           "astra_rcutils_snprintf: 'buffer' must not be null");
    }
    if (format == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_NULL_ARGUMENT,
                                           "astra_rcutils_snprintf: 'format' must not be null");
    }
    if (buffer_size == 0)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_INVALID_ARGUMENT,
                                           "astra_rcutils_snprintf: 'buffer_size' must be at least 1");
    }
    va_list args;
    va_start(args, format);
    const int written = std::vsnprintf(buffer, buffer_size, format, args);
    va_end(args);
    if (written < 0)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_ERROR,
                                           "astra_rcutils_snprintf: formatting failed (encoding error)");
    }
    if (static_cast<size_t>(written) >= buffer_size)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_BUFFER_TOO_SMALL,
                                           "astra_rcutils_snprintf: truncated, %d bytes required but buffer_size is "
                                           "%zu",
                                           written + 1, buffer_size);
    }
    return ASTRA_RCUTILS_RET_OK;
}

astra_rcutils_ret_t astra_rcutils_format_string(const astra_rcutils_allocator_t* allocator, char** out,
                                                const char* format, ...)
{
    set_out_null(out);
    if (allocator == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_NULL_ARGUMENT,
                                           "astra_rcutils_format_string: 'allocator' must not be null");
    }
    if (out == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_NULL_ARGUMENT,
                                           "astra_rcutils_format_string: 'out' must not be null");
    }
    if (format == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_NULL_ARGUMENT,
                                           "astra_rcutils_format_string: 'format' must not be null");
    }
    if (!astra_rcutils_allocator_is_valid(allocator))
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_INVALID_ARGUMENT,
                                           "astra_rcutils_format_string: allocator must provide all four callbacks");
    }

    va_list args;
    va_start(args, format);
    va_list measure_args;
    va_copy(measure_args, args);
    const int needed = std::vsnprintf(nullptr, 0, format, measure_args);
    va_end(measure_args);
    if (needed < 0)
    {
        va_end(args);
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_ERROR,
                                           "astra_rcutils_format_string: formatting failed (encoding error)");
    }
    const size_t size = static_cast<size_t>(needed) + 1;
    char* buffer = static_cast<char*>(astra_rcutils_allocate(size, allocator));
    if (buffer == nullptr)
    {
        va_end(args);
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_BAD_ALLOC,
                                           "astra_rcutils_format_string: failed to allocate %zu bytes", size);
    }
    const int written = std::vsnprintf(buffer, size, format, args);
    va_end(args);
    if (written < 0)
    {
        astra_rcutils_deallocate(buffer, allocator);
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_ERROR,
                                           "astra_rcutils_format_string: formatting failed (encoding error)");
    }
    *out = buffer;
    return ASTRA_RCUTILS_RET_OK;
}

} // extern "C"
