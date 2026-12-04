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
#ifndef ASTRA_RCLCPP_EXCEPTIONS_HPP_
#define ASTRA_RCLCPP_EXCEPTIONS_HPP_

/// The one exception type of this layer, and the helpers that raise it.

#include <stdexcept>
#include <string>

#include "astra/rcl/types.hpp"

namespace astra
{
    namespace rclcpp
    {

        /// A failure reported by astra_rcl below this layer, or by the type support
        /// lookup that precedes it (`docs/design/astra_rclcpp.md` §5).
        ///
        /// Every constructor and every operation that can fail throws this; nothing in
        /// this layer returns a bare error code. A callback is the one place where an
        /// exception is not propagated: the executor catches it instead (§5.1).
        class RCLError : public std::runtime_error
        {
        public:
            RCLError(astra_rcl_ret_t code, const std::string& message);

            /// The astra_rcl return code that caused the failure.
            ///
            /// For a failure that has no rcl code of its own (an unusable type support,
            /// a cross-context object) the closest code is used: ASTRA_RCL_RET_NOT_FOUND
            /// or ASTRA_RCL_RET_INVALID_ARGUMENT.
            astra_rcl_ret_t code() const noexcept { return code_; }

        private:
            astra_rcl_ret_t code_;
        };

        /// The calling thread's astra_rcl error state, or an empty string when unset.
        std::string last_error_message();

        /// Throw RCLError(code) with @p context and the calling thread's error state.
        [[noreturn]] void throw_rcl_error(astra_rcl_ret_t code, const std::string& context);

        /// Throw through throw_rcl_error() unless @p code is ASTRA_RCL_RET_OK.
        void ensure_rcl(astra_rcl_ret_t code, const std::string& context);

    } // namespace rclcpp
} // namespace astra

#endif // ASTRA_RCLCPP_EXCEPTIONS_HPP_
