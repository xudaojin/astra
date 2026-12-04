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
#include "astra/rcutils/filesystem.hpp"

#include <cerrno>
#include <cstdint>
#include <cstring>
#include <sys/stat.h>

#include "astra/rcutils/error_handling.hpp"

namespace
{

    enum class PathStatus
    {
        kFound,
        kMissing,
        kFailed
    };

    PathStatus stat_path(const char* path, struct stat* info)
    {
        if (::stat(path, info) == 0)
        {
            return PathStatus::kFound;
        }
        if (errno == ENOENT || errno == ENOTDIR)
        {
            return PathStatus::kMissing;
        }
        return PathStatus::kFailed;
    }

    size_t trailing_separator_count(const char* path, size_t length)
    {
        size_t count = 0;
        while (count < length && path[length - 1 - count] == '/')
        {
            ++count;
        }
        return count;
    }

    size_t leading_separator_count(const char* path, size_t length)
    {
        size_t count = 0;
        while (count < length && path[count] == '/')
        {
            ++count;
        }
        return count;
    }

} // namespace

extern "C" {

astra_rcutils_ret_t astra_rcutils_exists(const char* path, bool* exists)
{
    if (path == nullptr || exists == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_NULL_ARGUMENT,
                                           "astra_rcutils_exists: 'path' and 'exists' must not be null");
    }
    if (path[0] == '\0')
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_INVALID_ARGUMENT,
                                           "astra_rcutils_exists: 'path' must not be empty");
    }
    struct stat info;
    const PathStatus status = stat_path(path, &info);
    if (status == PathStatus::kMissing)
    {
        *exists = false;
        return ASTRA_RCUTILS_RET_OK;
    }
    if (status == PathStatus::kFailed)
    {
        const int saved_errno = errno;
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_ERROR, "astra_rcutils_exists: stat('%s') failed: %s", path,
                                           std::strerror(saved_errno));
    }
    *exists = true;
    return ASTRA_RCUTILS_RET_OK;
}

astra_rcutils_ret_t astra_rcutils_is_directory(const char* path, bool* is_directory)
{
    if (path == nullptr || is_directory == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_NULL_ARGUMENT,
                                           "astra_rcutils_is_directory: 'path' and 'is_directory' must not be null");
    }
    if (path[0] == '\0')
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_INVALID_ARGUMENT,
                                           "astra_rcutils_is_directory: 'path' must not be empty");
    }
    struct stat info;
    const PathStatus status = stat_path(path, &info);
    if (status == PathStatus::kMissing)
    {
        *is_directory = false;
        return ASTRA_RCUTILS_RET_OK;
    }
    if (status == PathStatus::kFailed)
    {
        const int saved_errno = errno;
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_ERROR, "astra_rcutils_is_directory: stat('%s') failed: %s",
                                           path, std::strerror(saved_errno));
    }
    *is_directory = S_ISDIR(info.st_mode) != 0;
    return ASTRA_RCUTILS_RET_OK;
}

astra_rcutils_ret_t astra_rcutils_is_file(const char* path, bool* is_file)
{
    if (path == nullptr || is_file == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_NULL_ARGUMENT,
                                           "astra_rcutils_is_file: 'path' and 'is_file' must not be null");
    }
    if (path[0] == '\0')
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_INVALID_ARGUMENT,
                                           "astra_rcutils_is_file: 'path' must not be empty");
    }
    struct stat info;
    const PathStatus status = stat_path(path, &info);
    if (status == PathStatus::kMissing)
    {
        *is_file = false;
        return ASTRA_RCUTILS_RET_OK;
    }
    if (status == PathStatus::kFailed)
    {
        const int saved_errno = errno;
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_ERROR, "astra_rcutils_is_file: stat('%s') failed: %s",
                                           path, std::strerror(saved_errno));
    }
    *is_file = S_ISREG(info.st_mode) != 0;
    return ASTRA_RCUTILS_RET_OK;
}

astra_rcutils_ret_t astra_rcutils_join_path(const char* left, const char* right,
                                            const astra_rcutils_allocator_t* allocator, char** out)
{
    if (out != nullptr)
    {
        *out = nullptr;
    }
    if (left == nullptr || right == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_NULL_ARGUMENT,
                                           "astra_rcutils_join_path: 'left' and 'right' must not be null");
    }
    if (allocator == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_NULL_ARGUMENT,
                                           "astra_rcutils_join_path: 'allocator' must not be null");
    }
    if (out == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_NULL_ARGUMENT,
                                           "astra_rcutils_join_path: 'out' must not be null");
    }
    if (!astra_rcutils_allocator_is_valid(allocator))
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_INVALID_ARGUMENT,
                                           "astra_rcutils_join_path: allocator must provide all four callbacks");
    }

    const size_t left_length = std::strlen(left);
    const size_t right_length = std::strlen(right);
    if (left_length == 0 || right_length == 0)
    {
        const char* source = (left_length == 0) ? right : left;
        const size_t length = (left_length == 0) ? right_length : left_length;
        char* copy = static_cast<char*>(astra_rcutils_allocate(length + 1, allocator));
        if (copy == nullptr)
        {
            ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_BAD_ALLOC,
                                               "astra_rcutils_join_path: failed to allocate %zu bytes", length + 1);
        }
        if (length > 0)
        {
            std::memcpy(copy, source, length);
        }
        copy[length] = '\0';
        *out = copy;
        return ASTRA_RCUTILS_RET_OK;
    }
    const size_t trailing = trailing_separator_count(left, left_length);
    const size_t leading = leading_separator_count(right, right_length);
    const size_t right_begin = (trailing > 0) ? leading : 0;
    const bool need_separator = (trailing == 0 && leading == 0);
    const size_t right_part_length = right_length - right_begin;

    size_t result_length = left_length;
    if (need_separator)
    {
        if (result_length == SIZE_MAX)
        {
            ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_BAD_ALLOC,
                                               "astra_rcutils_join_path: joined path length overflows size_t");
        }
        ++result_length;
    }
    if (result_length > SIZE_MAX - right_part_length)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_BAD_ALLOC,
                                           "astra_rcutils_join_path: joined path length overflows size_t");
    }
    result_length += right_part_length;
    if (result_length == SIZE_MAX)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_BAD_ALLOC,
                                           "astra_rcutils_join_path: joined path length overflows size_t");
    }
    ++result_length;

    char* result = static_cast<char*>(astra_rcutils_allocate(result_length, allocator));
    if (result == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_BAD_ALLOC,
                                           "astra_rcutils_join_path: failed to allocate %zu bytes", result_length);
    }
    size_t offset = 0;
    if (left_length > 0)
    {
        std::memcpy(result, left, left_length);
        offset = left_length;
    }
    if (need_separator)
    {
        result[offset] = '/';
        ++offset;
    }
    if (right_part_length > 0)
    {
        std::memcpy(result + offset, right + right_begin, right_part_length);
        offset += right_part_length;
    }
    result[offset] = '\0';
    *out = result;
    return ASTRA_RCUTILS_RET_OK;
}

} // extern "C"
