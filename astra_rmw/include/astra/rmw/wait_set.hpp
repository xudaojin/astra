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
#ifndef ASTRA_RMW_WAIT_SET_HPP_
#define ASTRA_RMW_WAIT_SET_HPP_

#include <cstddef>
#include <cstdint>

#include "astra/rmw/types.hpp"

namespace astra
{
    namespace rmw
    {

        class GuardCondition;
        class Subscription;

        /// A blocking wait over a fixed set of entities, created by
        /// Participant::CreateWaitSet().
        ///
        /// The wait set never owns the entities it watches: they must outlive their
        /// registration or be removed by their own destructor, which unregisters itself
        /// from every wait set that holds it. A wait set may outlive its Participant; Wait()
        /// then returns kNotInitialized instead of crashing.
        ///
        /// Threading: at most one thread may be inside Wait() per wait set, while Wake()
        /// may be called from any other thread.
        class WaitSet
        {
        public:
            virtual ~WaitSet();

            /// Watch @p subscription; it becomes ready when it has a sample to take.
            ///
            /// Errors: kInvalidArgument for a null pointer or an entity of another
            /// backend, kAlreadyExists when the same entity is added twice,
            /// kNotInitialized when the participant or backend is gone.
            virtual Result AddSubscription(Subscription* subscription) = 0;

            /// Watch @p guard_condition; it becomes ready while it holds a trigger that
            /// TakeTrigger() has not consumed yet.
            ///
            /// Errors: same as AddSubscription().
            virtual Result AddGuardCondition(GuardCondition* guard_condition) = 0;

            /// Block until at least one watched entity is ready, Wake() is called, or
            /// @p timeout_ns expires.
            ///
            /// @param timeout_ns   nanoseconds to wait; a negative value waits forever,
            ///                     0 polls once without blocking.
            /// @param[out] ready_count number of watched entities currently ready; must
            ///                     not be null. 0 is possible on a Wake() without any
            ///                     ready entity.
            ///
            /// Return values:
            ///  - Ok: something is ready, or Wake() was called; *ready_count is set.
            ///  - kTimeout: the deadline expired with nothing ready; *ready_count is 0.
            ///    This is a normal outcome, not a failure.
            ///  - kNotInitialized: the participant or the backend was destroyed (also
            ///    returned when that happens while the call is blocked).
            ///  - kInvalidArgument: a null @p ready_count.
            ///
            /// A Wake() that arrives before Wait() is not lost: it makes the next Wait()
            /// return immediately.
            virtual Result Wait(std::int64_t timeout_ns, std::size_t* ready_count) = 0;

            /// Make a concurrent or the next Wait() return Ok. Never blocks and is safe
            /// from any thread. A no-op after the participant was destroyed.
            virtual Result Wake() = 0;
        };

    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_WAIT_SET_HPP_
