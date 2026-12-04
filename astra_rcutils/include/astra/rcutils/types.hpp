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
#ifndef ASTRA_RCUTILS_TYPES_HPP_
#define ASTRA_RCUTILS_TYPES_HPP_

#include <cstddef>
#include <cstdint>

/// Result codes returned by every astra_rcutils C API.
///
/// ASTRA_RCUTILS_RET_OK is zero so that a zero-initialized value means success.
/// ASTRA_RCUTILS_RET_COUNT is not a valid return value; it is the length of the
/// error-code string table and is used for compile-time self checks.
enum astra_rcutils_ret_t
{
    ASTRA_RCUTILS_RET_OK = 0,
    ASTRA_RCUTILS_RET_ERROR,
    ASTRA_RCUTILS_RET_INVALID_ARGUMENT,
    ASTRA_RCUTILS_RET_BAD_ALLOC,
    ASTRA_RCUTILS_RET_UNSUPPORTED,
    ASTRA_RCUTILS_RET_NULL_ARGUMENT,
    ASTRA_RCUTILS_RET_BUFFER_TOO_SMALL,
    ASTRA_RCUTILS_RET_NOT_FOUND,
    ASTRA_RCUTILS_RET_ALREADY_EXISTS,
    ASTRA_RCUTILS_RET_INVALID_STATE,
    ASTRA_RCUTILS_RET_TIMEOUT,
    ASTRA_RCUTILS_RET_INTERNAL_ERROR,
    ASTRA_RCUTILS_RET_COUNT,
};

/// A point in time, in nanoseconds.
typedef int64_t astra_rcutils_time_point_value_t;

/// A time duration, in nanoseconds.
typedef int64_t astra_rcutils_duration_value_t;

#endif // ASTRA_RCUTILS_TYPES_HPP_
