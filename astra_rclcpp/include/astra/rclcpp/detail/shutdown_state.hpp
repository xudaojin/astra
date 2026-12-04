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
#ifndef ASTRA_RCLCPP_DETAIL_SHUTDOWN_STATE_HPP_
#define ASTRA_RCLCPP_DETAIL_SHUTDOWN_STATE_HPP_

/// The process-wide "everything must stop" flag and the executor registry that
/// makes it reach a thread blocked in a wait (`docs/design/astra_rclcpp.md` §4.4).

#include <atomic>

namespace astra
{
    namespace rclcpp
    {

        class Context;
        class Executor;

        namespace detail
        {

            /// Registers an executor so that a shutdown can interrupt it.
            ///
            /// The registry is a plain (mutex protected) list, not a second owner: an
            /// executor unregisters itself in its destructor.
            void register_executor(Executor* executor);
            void unregister_executor(Executor* executor);

            /// Ask every registered executor to return out of spin(). Called by shutdown()
            /// and by Context::shutdown().
            void request_stop_all();
            void request_stop_for(const Context* context);

            /// True once the process called shutdown().
            bool shutdown_requested() noexcept;

            /// Set the process-wide flag; called by shutdown().
            void set_shutdown_requested() noexcept;

            /// Clear it again; called by init() so that init/shutdown cycles work.
            void reset_shutdown_requested() noexcept;

        } // namespace detail
    } // namespace rclcpp
} // namespace astra

#endif // ASTRA_RCLCPP_DETAIL_SHUTDOWN_STATE_HPP_
