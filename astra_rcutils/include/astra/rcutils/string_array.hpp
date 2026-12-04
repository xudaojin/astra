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
#ifndef ASTRA_RCUTILS_STRING_ARRAY_HPP_
#define ASTRA_RCUTILS_STRING_ARRAY_HPP_

#include <cstddef>

#include "astra/rcutils/allocator.hpp"

extern "C" {

/// A growable array of owned C strings.
///
/// Invariants: 0 <= size <= capacity; data is null exactly when capacity is 0;
/// data[i] is non-null exactly for i < size; slots in [size, capacity) are null.
struct astra_rcutils_string_array_t
{
    char** data;
    size_t size;
    size_t capacity;
    astra_rcutils_allocator_t allocator;
};

/// Return an all-zero string array (allocator callbacks are null).
astra_rcutils_string_array_t astra_rcutils_get_zero_initialized_string_array(void);

/// Initialize a zero-initialized array with @p allocator. Must be called once.
astra_rcutils_ret_t astra_rcutils_string_array_init(astra_rcutils_string_array_t* array,
                                                    const astra_rcutils_allocator_t* allocator);

/// Release every element and the backing storage, then reset the struct to zero.
/// Idempotent: calling it twice, or on a zero-initialized struct, returns OK.
astra_rcutils_ret_t astra_rcutils_string_array_fini(astra_rcutils_string_array_t* array);

/// Resize to @p new_size. Shrinking deallocates the removed elements immediately.
astra_rcutils_ret_t astra_rcutils_string_array_resize(astra_rcutils_string_array_t* array, size_t new_size);

/// Append a copy of @p string as the last element.
astra_rcutils_ret_t astra_rcutils_string_array_append(astra_rcutils_string_array_t* array, const char* string);

/// Return true when both arrays have the same size and equal element strings.
bool astra_rcutils_string_array_eq(const astra_rcutils_string_array_t* lhs, const astra_rcutils_string_array_t* rhs);

} // extern "C"

#endif // ASTRA_RCUTILS_STRING_ARRAY_HPP_
