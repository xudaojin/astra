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
#ifndef ASTRA_RMW_LOG_SINK_HPP_
#define ASTRA_RMW_LOG_SINK_HPP_

namespace astra
{
    namespace rmw
    {

        /// The only channel through which a backend may emit diagnostics
        /// (docs/00-system-architecture.md §3.1, decision D2).
        ///
        /// This module does not depend on astra_logging: astra_rcl, which does, installs
        /// a forwarding implementation into BackendOptions::log_sink at Init(). When no
        /// sink is installed the backend stays silent and only reports failures through
        /// Result; a backend must never print to stdout/stderr on its own, so that a
        /// reused plugin cannot bypass the host logging policy.
        ///
        /// Severity scale (the values are part of the contract, the wording is not):
        ///   0 = debug, 1 = info, 2 = warning, 3 = error.
        struct LogSink
        {
            /// Report @p message. May be null, which means "no sink installed".
            ///
            /// Called synchronously from the thread that produced the diagnostic, never
            /// from a vendor callback thread, and never while the backend holds a lock it
            /// could re-enter, so the implementation may call back into astra. @p message
            /// is null terminated and points at storage owned by the backend that stays
            /// valid only for the duration of the call.
            void (*log)(void* user_data, int severity, const char* message) = nullptr;
            /// Opaque pointer handed back to @c log unchanged.
            void* user_data = nullptr;
        };

    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_LOG_SINK_HPP_
