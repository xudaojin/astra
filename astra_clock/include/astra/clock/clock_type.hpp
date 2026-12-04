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
#ifndef ASTRA_CLOCK_CLOCK_TYPE_HPP_
#define ASTRA_CLOCK_CLOCK_TYPE_HPP_

namespace astra
{
    namespace clock
    {

        /// The kind of time a Clock reports.
        ///
        /// The enumerator order is part of the frozen interface: kSystem, kSteady,
        /// kSimulation. Values travel inside TimeJump and are used by upper layers to
        /// decide whether a timestamp may be compared with wall clock time.
        enum class ClockType
        {
            /// Wall clock time (CLOCK_REALTIME): jumps when the system time is adjusted.
            kSystem,
            /// Monotonic time (CLOCK_MONOTONIC): never jumps backwards, but its epoch is
            /// an arbitrary boot instant and values are not comparable across processes.
            kSteady,
            /// Simulated time: only moves when set_time() is called.
            kSimulation,
        };

    } // namespace clock
} // namespace astra

#endif // ASTRA_CLOCK_CLOCK_TYPE_HPP_
