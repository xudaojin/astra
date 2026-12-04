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
#ifndef ASTRA_RCUTILS_ERROR_HANDLING_HPP_
#define ASTRA_RCUTILS_ERROR_HANDLING_HPP_

#include <cstddef>
#include <cstdint>

#include "astra/rcutils/types.hpp"

extern "C" {

/// The error state of the calling thread.
///
/// @c version is the layout/semantics version and is currently 1.
/// @c message is null when no error is set; otherwise it points at a
/// thread-local buffer of @c message_capacity bytes (currently 1024).
struct astra_rcutils_error_state_t
{
    int32_t version;
    const char* message;
    size_t message_capacity;
};

/// Reset the calling thread's error state and record @p success_ret as the
/// value that means "no error" for this thread. Safe to call repeatedly.
void astra_rcutils_initialize_error_handling(astra_rcutils_ret_t success_ret);

/// Set the calling thread's error state from a printf-style format string.
void astra_rcutils_set_error_state(const char* format, ...);

/// Set the calling thread's error state together with the file and line that
/// produced it. When @p ret equals the success sentinel the state is reset.
void astra_rcutils_set_error_state_with_ret(astra_rcutils_ret_t ret, const char* file, size_t line, const char* format,
                                            ...);

/// Return the calling thread's error state. Never null, lazily initialized, and
/// valid until the next error-state modification on the same thread.
const astra_rcutils_error_state_t* astra_rcutils_get_error_state(void);

/// Clear the calling thread's error state.
void astra_rcutils_reset_error_state(void);

/// Return a stable name for @p ret ("ASTRA_RCUTILS_RET_UNKNOWN" when out of range).
const char* astra_rcutils_ret_to_string(astra_rcutils_ret_t ret);

} // extern "C"

/// Set the calling thread's error state with the current file and line.
#define ASTRA_RCUTILS_SET_ERROR(...)                                                                                   \
    astra_rcutils_set_error_state_with_ret(ASTRA_RCUTILS_RET_ERROR, __FILE__, __LINE__, __VA_ARGS__)

/// Set the calling thread's error state with the current file and line, return @p ret.
#define ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ret, ...)                                                                   \
    do                                                                                                                 \
    {                                                                                                                  \
        astra_rcutils_set_error_state_with_ret((ret), __FILE__, __LINE__, __VA_ARGS__);                                \
        return (ret);                                                                                                  \
    }                                                                                                                  \
    while (0)

#endif // ASTRA_RCUTILS_ERROR_HANDLING_HPP_
