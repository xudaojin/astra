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
#ifndef ASTRA_RMW_FASTRTPS_SRC_GUARD_CONDITION_HPP_
#define ASTRA_RMW_FASTRTPS_SRC_GUARD_CONDITION_HPP_

#include <memory>

#include <fastdds/dds/core/condition/GuardCondition.hpp>

#include "astra/rmw/guard_condition.hpp"
#include "astra/rmw_fastrtps/detail/participant_state.hpp"
#include "astra/rmw_fastrtps/detail/watched_entity.hpp"

namespace astra
{
    namespace rmw
    {
        namespace fastrtps
        {

            /// Fast DDS guard condition: one dds::GuardCondition plus the wait sets that
            /// watch it.
            ///
            /// Fast DDS has no factory method for it in 2.14.7 (docs/design §3.3.2 #9), so
            /// the entity owns a heap allocated condition; the wait sets only hold the
            /// reference they attach.
            class FastddsGuardCondition final : public GuardCondition, public WatchedEntity
            {
            public:
                FastddsGuardCondition(std::shared_ptr<ParticipantState> state,
                                      std::unique_ptr<eprosima::fastdds::dds::GuardCondition> handle);
                ~FastddsGuardCondition() override;

                FastddsGuardCondition(const FastddsGuardCondition&) = delete;
                FastddsGuardCondition& operator=(const FastddsGuardCondition&) = delete;

                Result Trigger() override;
                bool TakeTrigger() override;

                // WatchedEntity, all called with ParticipantState::mutex held.
                eprosima::fastdds::dds::Condition& WaitCondition() override { return *handle_; }
                bool IsReadyLocked() const override;
                void ForgetWaitSet(FastddsWaitSet* wait_set) override;

            private:
                std::shared_ptr<ParticipantState> state_;
                std::unique_ptr<eprosima::fastdds::dds::GuardCondition> handle_;
            };

        } // namespace fastrtps
    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_FASTRTPS_SRC_GUARD_CONDITION_HPP_
