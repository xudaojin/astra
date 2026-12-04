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
#ifndef ASTRA_RMW_CYCLONEDDS_SRC_GUARD_CONDITION_HPP_
#define ASTRA_RMW_CYCLONEDDS_SRC_GUARD_CONDITION_HPP_

#include <memory>

#include <dds/dds.h>

#include "astra/rmw/guard_condition.hpp"
#include "astra/rmw_cyclonedds/detail/participant_state.hpp"
#include "astra/rmw_cyclonedds/detail/watched_entity.hpp"

namespace astra
{
    namespace rmw
    {
        namespace cyclonedds
        {

            /// Cyclone DDS guard condition: one dds_guardcondition entity plus the wait sets
            /// that watch it.
            class CycloneGuardCondition final : public GuardCondition, public WatchedEntity
            {
            public:
                CycloneGuardCondition(std::shared_ptr<ParticipantState> state, dds_entity_t handle);
                ~CycloneGuardCondition() override;

                CycloneGuardCondition(const CycloneGuardCondition&) = delete;
                CycloneGuardCondition& operator=(const CycloneGuardCondition&) = delete;

                Result Trigger() override;
                bool TakeTrigger() override;

                // WatchedEntity, all called with ParticipantState::mutex held.
                dds_entity_t WaitsetTrigger() const override { return handle_; }
                bool IsReadyLocked() const override;
                void ForgetWaitSet(CycloneWaitSet* wait_set) override;

            private:
                std::shared_ptr<ParticipantState> state_;
                dds_entity_t handle_{DDS_ENTITY_NIL};
            };

        } // namespace cyclonedds
    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_CYCLONEDDS_SRC_GUARD_CONDITION_HPP_
