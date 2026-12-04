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
#ifndef ASTRA_RCUTILS_ALLOCATOR_HPP_
#define ASTRA_RCUTILS_ALLOCATOR_HPP_

#include <cstddef>

#include "astra/rcutils/types.hpp"

extern "C" {

/// A C-compatible allocator: every callback receives the same @c state pointer.
///
/// The four callbacks must behave like malloc/free/realloc/calloc and must not
/// throw. The struct is passed and returned by value; the field order is ABI.
struct astra_rcutils_allocator_t
{
    void* state;
    void* (*allocate)(void* state, size_t size);
    void (*deallocate)(void* state, void* pointer);
    void* (*reallocate)(void* state, void* pointer, size_t size);
    void* (*zero_allocate)(void* state, size_t number_of_elements, size_t size_of_element);
};

/// Return an allocator whose callbacks and state are all null.
astra_rcutils_allocator_t astra_rcutils_get_zero_initialized_allocator(void);

/// Return a copy of the process-wide default allocator (malloc/free/realloc/calloc).
astra_rcutils_allocator_t astra_rcutils_get_default_allocator(void);

/// Return true when all four callbacks are non-null.
bool astra_rcutils_allocator_is_valid(const astra_rcutils_allocator_t* allocator);

/// Replace the process-wide default allocator.
astra_rcutils_ret_t astra_rcutils_set_default_allocator(const astra_rcutils_allocator_t* allocator);

/// Return the address of the process-wide default allocator storage.
///
/// The address is stable for the lifetime of the process; the contents reflect
/// the current default allocator and change when set_default_allocator succeeds.
const astra_rcutils_allocator_t* astra_rcutils_get_default_allocator_handle(void);

/// Allocate @p size bytes. Returns null when the allocator is unusable or the
/// underlying allocation fails. Does not set the error state.
static inline void* astra_rcutils_allocate(size_t size, const astra_rcutils_allocator_t* allocator)
{
    if (allocator == nullptr || allocator->allocate == nullptr)
    {
        return nullptr;
    }
    return allocator->allocate(allocator->state, size);
}

/// Deallocate @p pointer. A null pointer is a no-op. Does not set the error state.
static inline void astra_rcutils_deallocate(void* pointer, const astra_rcutils_allocator_t* allocator)
{
    if (pointer == nullptr || allocator == nullptr || allocator->deallocate == nullptr)
    {
        return;
    }
    allocator->deallocate(allocator->state, pointer);
}

/// Reallocate @p pointer to @p size bytes. Does not set the error state.
static inline void* astra_rcutils_reallocate(void* pointer, size_t size, const astra_rcutils_allocator_t* allocator)
{
    if (allocator == nullptr || allocator->reallocate == nullptr)
    {
        return nullptr;
    }
    return allocator->reallocate(allocator->state, pointer, size);
}

/// Allocate @p number_of_elements * @p size_of_element zeroed bytes.
/// Does not set the error state.
static inline void* astra_rcutils_zero_allocate(size_t number_of_elements, size_t size_of_element,
                                                const astra_rcutils_allocator_t* allocator)
{
    if (allocator == nullptr || allocator->zero_allocate == nullptr)
    {
        return nullptr;
    }
    return allocator->zero_allocate(allocator->state, number_of_elements, size_of_element);
}

} // extern "C"

#endif // ASTRA_RCUTILS_ALLOCATOR_HPP_
