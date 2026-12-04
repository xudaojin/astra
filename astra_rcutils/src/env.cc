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
#include "astra/rcutils/env.hpp"

#include <cstdlib>

#include "astra/rcutils/error_handling.hpp"
#include "astra/rcutils/string.hpp"

extern "C" {

astra_rcutils_ret_t astra_rcutils_get_env(const char* name, const astra_rcutils_allocator_t* allocator, char** value)
{
    if (value != nullptr)
    {
        *value = nullptr;
    }
    if (name == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_NULL_ARGUMENT,
                                           "astra_rcutils_get_env: 'name' must not be null");
    }
    if (name[0] == '\0')
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_INVALID_ARGUMENT,
                                           "astra_rcutils_get_env: 'name' must not be empty");
    }
    if (allocator == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_NULL_ARGUMENT,
                                           "astra_rcutils_get_env: 'allocator' must not be null");
    }
    if (value == nullptr)
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_NULL_ARGUMENT,
                                           "astra_rcutils_get_env: 'value' must not be null");
    }
    if (!astra_rcutils_allocator_is_valid(allocator))
    {
        ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_INVALID_ARGUMENT,
                                           "astra_rcutils_get_env: allocator must provide all four callbacks");
    }
    const char* environment_value = ::getenv(name);
    if (environment_value == nullptr)
    {
        return ASTRA_RCUTILS_RET_OK;
    }
    return astra_rcutils_strdup(environment_value, allocator, value);
}

} // extern "C"
