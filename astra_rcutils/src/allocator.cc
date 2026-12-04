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
#include "astra/rcutils/allocator.hpp"

#include <pthread.h>

#include <cstdlib>

#include "astra/rcutils/error_handling.hpp"

namespace
{

    void* default_allocate(void* /*state*/, size_t size) { return std::malloc(size); }

    void default_deallocate(void* /*state*/, void* pointer) { std::free(pointer); }

    void* default_reallocate(void* /*state*/, void* pointer, size_t size) { return std::realloc(pointer, size); }

    void* default_zero_allocate(void* /*state*/, size_t number_of_elements, size_t size_of_element)
    {
        return std::calloc(number_of_elements, size_of_element);
    }

    pthread_mutex_t g_default_allocator_mutex = PTHREAD_MUTEX_INITIALIZER;

    astra_rcutils_allocator_t g_default_allocator = {
        nullptr, default_allocate, default_deallocate, default_reallocate, default_zero_allocate,
    };

    void lock_default_allocator() { (void)pthread_mutex_lock(&g_default_allocator_mutex); }

    void unlock_default_allocator() { (void)pthread_mutex_unlock(&g_default_allocator_mutex); }

} // namespace

extern "C" {

astra_rcutils_allocator_t astra_rcutils_get_zero_initialized_allocator(void)
{
    astra_rcutils_allocator_t allocator = {nullptr, nullptr, nullptr, nullptr, nullptr};
    return allocator;
}

astra_rcutils_allocator_t astra_rcutils_get_default_allocator(void)
{
    lock_default_allocator();
    const astra_rcutils_allocator_t copy = g_default_allocator;
    unlock_default_allocator();
    return copy;
}

bool astra_rcutils_allocator_is_valid(const astra_rcutils_allocator_t* allocator)
{
    if (allocator == nullptr)
    {
        return false;
    }
    return allocator->allocate != nullptr && allocator->deallocate != nullptr && allocator->reallocate != nullptr &&
        allocator->zero_allocate != nullptr;
}

astra_rcutils_ret_t astra_rcutils_set_default_allocator(const astra_rcutils_allocator_t* allocator)
{
    if (allocator == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_NULL_ARGUMENT,
                                           "astra_rcutils_set_default_allocator: 'allocator' must not be null");
    }
    if (!astra_rcutils_allocator_is_valid(allocator))
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_INVALID_ARGUMENT,
                                           "astra_rcutils_set_default_allocator: allocator must provide all four "
                                           "callbacks");
    }
    lock_default_allocator();
    g_default_allocator = *allocator;
    unlock_default_allocator();
    return ASTRA_RCUTILS_RET_OK;
}

const astra_rcutils_allocator_t* astra_rcutils_get_default_allocator_handle(void) { return &g_default_allocator; }

} // extern "C"
