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
#ifndef ASTRA_RMW_GUARD_CONDITION_HPP_
#define ASTRA_RMW_GUARD_CONDITION_HPP_

#include "astra/rmw/types.hpp"

namespace astra
{
    namespace rmw
    {

        /// A manual, thread safe wake source for a WaitSet, created by
        /// Participant::CreateGuardCondition().
        ///
        /// The classic use is an executor shutdown flag: the waiter blocks in
        /// WaitSet::Wait(), another thread calls Trigger(), the wait returns and the
        /// waiter consumes the trigger with TakeTrigger(). Triggers are edges, not
        /// counters: two Trigger() calls before a TakeTrigger() are one pending trigger.
        ///
        /// Lifetime: may outlive its Participant; Trigger() then returns kNotInitialized
        /// and TakeTrigger() returns false.
        class GuardCondition
        {
        public:
            virtual ~GuardCondition();

            /// Mark the condition as triggered and wake every wait set that watches it.
            /// Safe from any thread; never blocks.
            virtual Result Trigger() = 0;

            /// Consume a pending trigger. True when one was pending, false otherwise
            /// (including after the participant was destroyed).
            virtual bool TakeTrigger() = 0;
        };

    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_GUARD_CONDITION_HPP_
