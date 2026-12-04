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
#ifndef ASTRA_RMW_FASTRTPS_SRC_WAIT_SET_HPP_
#define ASTRA_RMW_FASTRTPS_SRC_WAIT_SET_HPP_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include <fastdds/dds/core/condition/GuardCondition.hpp>
#include <fastdds/dds/core/condition/WaitSet.hpp>

#include "astra/rmw/types.hpp"
#include "astra/rmw/wait_set.hpp"
#include "astra/rmw_fastrtps/detail/participant_state.hpp"
#include "astra/rmw_fastrtps/detail/watched_entity.hpp"

namespace astra
{
    namespace rmw
    {
        namespace fastrtps
        {

            /// Fast DDS wait set over a fixed set of entities.
            ///
            /// The DDS wait set is attached to an internal guard condition so Wake() has
            /// something to set; that condition is never counted as ready, so "woken without
            /// data" reports ready_count 0 (contract case g).
            class FastddsWaitSet final : public WaitSet
            {
            public:
                FastddsWaitSet(std::shared_ptr<ParticipantState> state,
                               std::unique_ptr<eprosima::fastdds::dds::WaitSet> waitset,
                               std::unique_ptr<eprosima::fastdds::dds::GuardCondition> wake_condition);
                ~FastddsWaitSet() override;

                FastddsWaitSet(const FastddsWaitSet&) = delete;
                FastddsWaitSet& operator=(const FastddsWaitSet&) = delete;

                /// Attach the internal wake condition; called once by the participant before
                /// the object is handed to the caller, so a failure can still be reported.
                Result Initialize();

                Result AddSubscription(Subscription* subscription) override;
                Result AddGuardCondition(GuardCondition* guard_condition) override;
                Result Wait(std::int64_t timeout_ns, std::size_t* ready_count) override;
                Result Wake() override;

                /// Drop @p entity from the registrations; called by entity destructors with
                /// ParticipantState::mutex held.
                void ForgetObserver(WatchedEntity* entity);

            private:
                /// Attach @p entity and register it; caller holds ParticipantState::mutex.
                Result AttachLocked(WatchedEntity* entity, const char* where);

                /// How many watched entities are semantically ready right now (no self trigger).
                std::size_t ReadyCountLocked() const;

                std::shared_ptr<ParticipantState> state_;
                std::unique_ptr<eprosima::fastdds::dds::WaitSet> waitset_;
                std::unique_ptr<eprosima::fastdds::dds::GuardCondition> wake_condition_;
                std::vector<WatchedEntity*> registrations_;
                bool wake_pending_{false};
            };

        } // namespace fastrtps
    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_FASTRTPS_SRC_WAIT_SET_HPP_
