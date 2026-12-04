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
#include "astra/rcl/errors.hpp"

#include "astra/rcl/detail/state.hpp"
#include "astra/rcutils/error_handling.hpp"

extern "C" {

const char* astra_rcl_ret_to_string(astra_rcl_ret_t ret)
{
    switch (ret)
    {
    case ASTRA_RCL_RET_OK:
        return "ASTRA_RCL_RET_OK";
    case ASTRA_RCL_RET_ERROR:
        return "ASTRA_RCL_RET_ERROR";
    case ASTRA_RCL_RET_INVALID_ARGUMENT:
        return "ASTRA_RCL_RET_INVALID_ARGUMENT";
    case ASTRA_RCL_RET_INVALID_STATE:
        return "ASTRA_RCL_RET_INVALID_STATE";
    case ASTRA_RCL_RET_NOT_INITIALIZED:
        return "ASTRA_RCL_RET_NOT_INITIALIZED";
    case ASTRA_RCL_RET_ALREADY_INITIALIZED:
        return "ASTRA_RCL_RET_ALREADY_INITIALIZED";
    case ASTRA_RCL_RET_TIMEOUT:
        return "ASTRA_RCL_RET_TIMEOUT";
    case ASTRA_RCL_RET_MESSAGE_TYPE_MISMATCH:
        return "ASTRA_RCL_RET_MESSAGE_TYPE_MISMATCH";
    case ASTRA_RCL_RET_QOS_INCOMPATIBLE:
        return "ASTRA_RCL_RET_QOS_INCOMPATIBLE";
    case ASTRA_RCL_RET_SERIALIZE_FAILED:
        return "ASTRA_RCL_RET_SERIALIZE_FAILED";
    case ASTRA_RCL_RET_DESERIALIZE_FAILED:
        return "ASTRA_RCL_RET_DESERIALIZE_FAILED";
    case ASTRA_RCL_RET_BAD_ALLOC:
        return "ASTRA_RCL_RET_BAD_ALLOC";
    case ASTRA_RCL_RET_NOT_FOUND:
        return "ASTRA_RCL_RET_NOT_FOUND";
    case ASTRA_RCL_RET_ALREADY_EXISTS:
        return "ASTRA_RCL_RET_ALREADY_EXISTS";
    case ASTRA_RCL_RET_UNSUPPORTED:
        return "ASTRA_RCL_RET_UNSUPPORTED";
    case ASTRA_RCL_RET_COUNT:
        break;
    }
    return "ASTRA_RCL_RET_UNKNOWN";
}

const char* astra_rcl_get_error_string(void)
{
    return astra::rcl::GuardedString("get_error_string",
                                     [&]() -> const char*
                                     {
                                         const astra_rcutils_error_state_t* state = astra_rcutils_get_error_state();
                                         if (state == nullptr || state->message == nullptr)
                                         {
                                             return "";
                                         }
                                         return state->message;
                                     });
}

} // extern "C"
