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
#ifndef ASTRA_RMW_FASTRTPS_SRC_WATCHED_ENTITY_HPP_
#define ASTRA_RMW_FASTRTPS_SRC_WATCHED_ENTITY_HPP_

#include <cstddef>
#include <vector>

namespace eprosima
{
    namespace fastdds
    {
        namespace dds
        {
            class Condition;
        } // namespace dds
    } // namespace fastdds
} // namespace eprosima

namespace astra
{
    namespace rmw
    {
        namespace fastrtps
        {

            class FastddsWaitSet;

            /// What a WaitSet may ask a watched entity; implemented by FastddsSubscription
            /// and FastddsGuardCondition.
            ///
            /// Every method is called with ParticipantState::mutex held by the caller. That
            /// is what makes "the entity is still alive" and "its DDS condition is still
            /// usable" one decision instead of a race between two.
            class WatchedEntity
            {
            public:
                virtual ~WatchedEntity();

                /// The Fast DDS condition a wait set attaches to: the subscription's status
                /// condition (data_available) or the guard condition itself.
                virtual eprosima::fastdds::dds::Condition& WaitCondition() = 0;

                /// Semantic readiness: a sample is buffered for Take(), or a trigger is pending.
                virtual bool IsReadyLocked() const = 0;

                /// Called by ~FastddsWaitSet while holding ParticipantState::mutex, so a
                /// destroyed wait set never stays referenced by a watched entity.
                virtual void ForgetWaitSet(FastddsWaitSet* wait_set) = 0;

                // Bookkeeping of "which wait sets watch me". Not part of the interface above
                // because it is neither virtual nor polled; every method requires
                // ParticipantState::mutex to be held.

                /// Remember @p wait_set; false when it was already registered.
                bool RegisterWaitSet(FastddsWaitSet* wait_set);
                /// Forget @p wait_set (idempotent).
                void UnregisterWaitSet(FastddsWaitSet* wait_set);
                /// Tell every wait set to forget this entity; used by the destructors.
                std::size_t ForgetAllWaitSets();

            private:
                std::vector<FastddsWaitSet*> wait_sets_;
            };

        } // namespace fastrtps
    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_FASTRTPS_SRC_WATCHED_ENTITY_HPP_
