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
#include "astra/rclcpp/exceptions.hpp"

#include "astra/rcl/errors.hpp"

namespace astra
{
    namespace rclcpp
    {

        RCLError::RCLError(astra_rcl_ret_t code, const std::string& message) : std::runtime_error(message), code_(code)
        {
        }

        std::string last_error_message()
        {
            const char* text = astra_rcl_get_error_string();
            return (text == nullptr) ? std::string() : std::string(text);
        }

        void throw_rcl_error(astra_rcl_ret_t code, const std::string& context)
        {
            const std::string detail = last_error_message();
            if (detail.empty())
            {
                throw RCLError(code, context + ": " + astra_rcl_ret_to_string(code));
            }
            throw RCLError(code, context + ": " + detail);
        }

        void ensure_rcl(astra_rcl_ret_t code, const std::string& context)
        {
            if (code != ASTRA_RCL_RET_OK)
            {
                throw_rcl_error(code, context);
            }
        }

    } // namespace rclcpp
} // namespace astra
