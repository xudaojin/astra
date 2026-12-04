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
#include "astra/rcpputils/exceptions.hpp"

#include <stdexcept>
#include <string>

namespace astra::rcpputils
{
    namespace
    {

        const char* const kNoErrorStateText = "<no error state set>";

        /// The calling thread's error state text, or a placeholder when unset.
        std::string error_state_text()
        {
            const astra_rcutils_error_state_t* state = astra_rcutils_get_error_state();
            if (state == nullptr || state->message == nullptr)
            {
                return std::string(kNoErrorStateText);
            }
            return std::string(state->message);
        }

    } // namespace

    void throw_from_rcutils_ret(astra_rcutils_ret_t ret)
    {
        std::string message(astra_rcutils_ret_to_string(ret));
        message += ": ";
        message += error_state_text();
        throw std::runtime_error(message);
    }

    void ensure_ok(astra_rcutils_ret_t ret)
    {
        if (ret != ASTRA_RCUTILS_RET_OK)
        {
            throw_from_rcutils_ret(ret);
        }
    }

} // namespace astra::rcpputils
