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
#include "astra/rclcpp/detail/rcl_call_scope.hpp"

#include "astra/rclcpp/type_support.hpp"

namespace astra
{
    namespace rclcpp
    {
        namespace detail
        {
            namespace
            {

                /// The TypeSupportHandle of the astra_rcl call running on this thread, if any.
                ///
                /// A pointer to pointer, because the scope has to restore the previous value on
                /// destruction and the TypeSupportHandle itself is owned elsewhere.
                thread_local const typesupport::TypeSupportPtr* current_scope = nullptr;

            } // namespace

            RclCallScope::RclCallScope(const typesupport::TypeSupportPtr& type_support) : previous_(current_scope)
            {
                current_scope = &type_support;
            }

            RclCallScope::~RclCallScope() { current_scope = previous_; }

            const typesupport::TypeSupportPtr* RclCallScope::current() noexcept { return current_scope; }

        } // namespace detail
    } // namespace rclcpp
} // namespace astra
