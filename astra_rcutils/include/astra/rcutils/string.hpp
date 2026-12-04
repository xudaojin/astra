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
#ifndef ASTRA_RCUTILS_STRING_HPP_
#define ASTRA_RCUTILS_STRING_HPP_

#include <cstddef>

#include "astra/rcutils/allocator.hpp"

extern "C" {

/// Duplicate @p string using @p allocator and store the copy in @p out.
/// Sets @p *out to null before allocating; on failure @p *out stays null.
astra_rcutils_ret_t astra_rcutils_strdup(const char* string, const astra_rcutils_allocator_t* allocator, char** out);

/// Duplicate at most @p n bytes of @p string, always null-terminating the copy.
astra_rcutils_ret_t astra_rcutils_strndup(const char* string, size_t n, const astra_rcutils_allocator_t* allocator,
                                          char** out);

/// Format into the caller-provided @p buffer of @p buffer_size bytes.
///
/// Returns ASTRA_RCUTILS_RET_OK when the whole result fits (length is
/// strlen(buffer)), ASTRA_RCUTILS_RET_BUFFER_TOO_SMALL when truncated (buffer
/// still holds a valid null-terminated prefix), and sets the error state.
astra_rcutils_ret_t astra_rcutils_snprintf(char* buffer, size_t buffer_size, const char* format, ...);

/// Format into a newly allocated string owned by the caller.
astra_rcutils_ret_t astra_rcutils_format_string(const astra_rcutils_allocator_t* allocator, char** out,
                                                const char* format, ...);

} // extern "C"

#endif // ASTRA_RCUTILS_STRING_HPP_
