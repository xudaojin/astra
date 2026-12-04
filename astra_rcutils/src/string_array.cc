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
#include "astra/rcutils/string_array.hpp"

#include <cstdint>
#include <cstring>

#include "astra/rcutils/error_handling.hpp"
#include "astra/rcutils/string.hpp"

namespace
{

    constexpr size_t kInitialCapacity = 8;

    bool is_zero_initialized_allocator(const astra_rcutils_allocator_t& allocator)
    {
        return allocator.state == nullptr && allocator.allocate == nullptr && allocator.deallocate == nullptr &&
            allocator.reallocate == nullptr && allocator.zero_allocate == nullptr;
    }

} // namespace

extern "C" {

astra_rcutils_string_array_t astra_rcutils_get_zero_initialized_string_array(void)
{
    astra_rcutils_string_array_t array = {nullptr, 0, 0, astra_rcutils_get_zero_initialized_allocator()};
    return array;
}

astra_rcutils_ret_t astra_rcutils_string_array_init(astra_rcutils_string_array_t* array,
                                                    const astra_rcutils_allocator_t* allocator)
{
    if (array == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_NULL_ARGUMENT,
                                           "astra_rcutils_string_array_init: 'array' must not be null");
    }
    if (allocator == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_NULL_ARGUMENT,
                                           "astra_rcutils_string_array_init: 'allocator' must not be null");
    }
    if (array->data != nullptr || array->size != 0 || array->capacity != 0 ||
        !is_zero_initialized_allocator(array->allocator))
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_INVALID_STATE,
                                           "astra_rcutils_string_array_init: array must be zero-initialized");
    }
    if (!astra_rcutils_allocator_is_valid(allocator))
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(
            ASTRA_RCUTILS_RET_INVALID_ARGUMENT,
            "astra_rcutils_string_array_init: allocator must provide all four callbacks");
    }
    array->allocator = *allocator;
    return ASTRA_RCUTILS_RET_OK;
}

astra_rcutils_ret_t astra_rcutils_string_array_fini(astra_rcutils_string_array_t* array)
{
    if (array == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_NULL_ARGUMENT,
                                           "astra_rcutils_string_array_fini: 'array' must not be null");
    }
    if (astra_rcutils_allocator_is_valid(&array->allocator))
    {
        for (size_t i = 0; i < array->size; ++i)
        {
            if (array->data != nullptr && array->data[i] != nullptr)
            {
                astra_rcutils_deallocate(array->data[i], &array->allocator);
            }
        }
        if (array->data != nullptr)
        {
            astra_rcutils_deallocate(array->data, &array->allocator);
        }
    }
    array->data = nullptr;
    array->size = 0;
    array->capacity = 0;
    array->allocator = astra_rcutils_get_zero_initialized_allocator();
    return ASTRA_RCUTILS_RET_OK;
}

astra_rcutils_ret_t astra_rcutils_string_array_resize(astra_rcutils_string_array_t* array, size_t new_size)
{
    if (array == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_NULL_ARGUMENT,
                                           "astra_rcutils_string_array_resize: 'array' must not be null");
    }
    if (!astra_rcutils_allocator_is_valid(&array->allocator))
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_INVALID_STATE,
                                           "astra_rcutils_string_array_resize: array is not initialized");
    }
    if (array->data == nullptr && (array->size != 0 || array->capacity != 0))
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_INVALID_STATE,
                                           "astra_rcutils_string_array_resize: array metadata is inconsistent");
    }

    if (new_size < array->size)
    {
        for (size_t i = new_size; i < array->size; ++i)
        {
            if (array->data[i] != nullptr)
            {
                astra_rcutils_deallocate(array->data[i], &array->allocator);
                array->data[i] = nullptr;
            }
        }
        array->size = new_size;
        return ASTRA_RCUTILS_RET_OK;
    }
    if (new_size == array->size)
    {
        return ASTRA_RCUTILS_RET_OK;
    }

    size_t new_capacity = (array->capacity == 0) ? kInitialCapacity : array->capacity;
    while (new_capacity < new_size)
    {
        if (new_capacity > SIZE_MAX / 2)
        {
            new_capacity = new_size;
            break;
        }
        new_capacity *= 2;
    }
    if (new_capacity > SIZE_MAX / sizeof(char*))
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_BAD_ALLOC,
                                           "astra_rcutils_string_array_resize: %zu elements exceed the addressable "
                                           "size",
                                           new_size);
    }
    if (new_capacity != array->capacity)
    {
        void* resized = astra_rcutils_reallocate(array->data, new_capacity * sizeof(char*), &array->allocator);
        if (resized == nullptr)
        {
            ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_BAD_ALLOC,
                                               "astra_rcutils_string_array_resize: failed to allocate %zu bytes",
                                               new_capacity * sizeof(char*));
        }
        array->data = static_cast<char**>(resized);
    }
    for (size_t i = array->size; i < new_capacity; ++i)
    {
        array->data[i] = nullptr;
    }
    array->capacity = new_capacity;
    array->size = new_size;
    return ASTRA_RCUTILS_RET_OK;
}

astra_rcutils_ret_t astra_rcutils_string_array_append(astra_rcutils_string_array_t* array, const char* string)
{
    if (array == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_NULL_ARGUMENT,
                                           "astra_rcutils_string_array_append: 'array' must not be null");
    }
    if (string == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_NULL_ARGUMENT,
                                           "astra_rcutils_string_array_append: 'string' must not be null");
    }
    if (!astra_rcutils_allocator_is_valid(&array->allocator))
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_INVALID_STATE,
                                           "astra_rcutils_string_array_append: array is not initialized");
    }
    char* copy = nullptr;
    const astra_rcutils_ret_t duplicate_ret = astra_rcutils_strdup(string, &array->allocator, &copy);
    if (duplicate_ret != ASTRA_RCUTILS_RET_OK)
    {
        return duplicate_ret;
    }
    const astra_rcutils_ret_t resize_ret = astra_rcutils_string_array_resize(array, array->size + 1);
    if (resize_ret != ASTRA_RCUTILS_RET_OK)
    {
        astra_rcutils_deallocate(copy, &array->allocator);
        return resize_ret;
    }
    array->data[array->size - 1] = copy;
    return ASTRA_RCUTILS_RET_OK;
}

bool astra_rcutils_string_array_eq(const astra_rcutils_string_array_t* lhs, const astra_rcutils_string_array_t* rhs)
{
    if (lhs == nullptr || rhs == nullptr)
    {
        return false;
    }
    if (lhs->size != rhs->size)
    {
        return false;
    }
    for (size_t i = 0; i < lhs->size; ++i)
    {
        const char* left_element = (lhs->data != nullptr) ? lhs->data[i] : nullptr;
        const char* right_element = (rhs->data != nullptr) ? rhs->data[i] : nullptr;
        if (left_element == nullptr || right_element == nullptr)
        {
            if (left_element != right_element)
            {
                return false;
            }
            continue;
        }
        if (std::strcmp(left_element, right_element) != 0)
        {
            return false;
        }
    }
    return true;
}

} // extern "C"
