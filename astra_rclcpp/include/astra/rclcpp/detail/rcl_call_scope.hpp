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
#ifndef ASTRA_RCLCPP_DETAIL_RCL_CALL_SCOPE_HPP_
#define ASTRA_RCLCPP_DETAIL_RCL_CALL_SCOPE_HPP_

/// The thread-local type support that the current astra_rcl call has to use.

#include "astra/typesupport/type_support.hpp"

namespace astra
{
    namespace rclcpp
    {
        namespace detail
        {

            /// Publishes the TypeSupportHandle of the entity that is calling into astra_rcl.
            ///
            /// Why this exists: the C ABI of astra_rcl is type erased down to four plain
            /// function pointers (astra/rcl/type_support.hpp), and none of them receives the
            /// per-entity state. A vtable therefore cannot be bound to one publisher's
            /// TypeSupportHandle by construction. Since astra_rcl calls serialize/deserialize
            /// synchronously on the calling thread, astra::rclcpp installs the entity's
            /// TypeSupportHandle for exactly the duration of that call, which keeps one instance
            /// per entity (and lets a test inject a counting wrapper) instead of one
            /// process-wide instance per message type.
            ///
            /// Thread safety: the state is per thread, so two threads publishing at the same
            /// time never observe each other's scope. Nesting is allowed and restored.
            class RclCallScope
            {
            public:
                explicit RclCallScope(const typesupport::TypeSupportPtr& type_support);
                ~RclCallScope();

                RclCallScope(const RclCallScope&) = delete;
                RclCallScope& operator=(const RclCallScope&) = delete;

                /// The TypeSupportHandle installed on this thread, or null outside a scope.
                static const typesupport::TypeSupportPtr* current() noexcept;

            private:
                const typesupport::TypeSupportPtr* previous_;
            };

        } // namespace detail
    } // namespace rclcpp
} // namespace astra

#endif // ASTRA_RCLCPP_DETAIL_RCL_CALL_SCOPE_HPP_
