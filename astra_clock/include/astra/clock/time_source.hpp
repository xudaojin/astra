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
#ifndef ASTRA_CLOCK_TIME_SOURCE_HPP_
#define ASTRA_CLOCK_TIME_SOURCE_HPP_

namespace astra
{
    namespace clock
    {

        class SimulationClock;

        /// Extension point for a clock source that lives outside this module.
        ///
        /// The frozen part of the module is the clock abstraction; a source such as a
        /// DDS /clock topic reader (or, later, a gPTP daemon) is an implementation of
        /// this interface that drives a SimulationClock through set_time(). Adding a
        /// source never requires changing Clock, ClockType or SimulationClock.
        ///
        /// Thread safety: the base implementation stores one pointer and is not
        /// synchronized. A derived source that starts a listener must serialize attach()
        /// and detach() itself, and must detach before the clock it drives is destroyed.
        class TimeSource
        {
        public:
            /// Stops nothing by itself; a derived source must call detach() in its
            /// destructor when it subscribed to anything.
            virtual ~TimeSource();

            /// Start serving @p clock. The base implementation only records the pointer
            /// and returns true, or false when @p clock is null or this source is already
            /// attached to a different clock; re-attaching the same clock is idempotent
            /// and returns true. A derived source overrides this to start its listener
            /// and calls TimeSource::attach() first to validate and record.
            virtual bool attach(SimulationClock* clock);

            /// Stop serving the current clock; false when not attached. The base
            /// implementation only clears the pointer.
            virtual bool detach();

            /// A stable, human readable name for diagnostics; never null.
            virtual const char* name() const = 0;

        protected:
            /// The attached clock, or nullptr when detached.
            SimulationClock* clock() const noexcept { return clock_; }

        private:
            SimulationClock* clock_ = nullptr;
        };

    } // namespace clock
} // namespace astra

#endif // ASTRA_CLOCK_TIME_SOURCE_HPP_
