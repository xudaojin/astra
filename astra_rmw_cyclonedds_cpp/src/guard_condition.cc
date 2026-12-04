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
#include "astra/rmw_cyclonedds/detail/guard_condition.hpp"

#include <memory>
#include <mutex>
#include <utility>

#include <dds/dds.h>

#include "astra/rmw/types.hpp"
#include "astra/rmw_cyclonedds/detail/dds_error.hpp"
#include "astra/rmw_cyclonedds/detail/participant_state.hpp"

namespace astra
{
    namespace rmw
    {
        namespace cyclonedds
        {

            CycloneGuardCondition::CycloneGuardCondition(std::shared_ptr<ParticipantState> state, dds_entity_t handle) :
                state_(std::move(state)), handle_(handle)
            {
            }

            CycloneGuardCondition::~CycloneGuardCondition()
            {
                std::lock_guard<std::mutex> lock(state_->mutex);
                // Detach from every wait set first: a wait set that still holds this pointer
                // while the object dies must never be reachable from a later readiness check.
                static_cast<void>(ForgetAllWaitSets());
                if (state_->alive && handle_ != DDS_ENTITY_NIL)
                {
                    static_cast<void>(dds_delete(handle_));
                }
                handle_ = DDS_ENTITY_NIL;
            }

            Result CycloneGuardCondition::Trigger()
            {
                std::lock_guard<std::mutex> lock(state_->mutex);
                if (!state_->IsAliveLocked())
                {
                    return LocalFailure(ErrorCode::kNotInitialized, "GuardCondition::Trigger",
                                        "the participant is gone");
                }
                const dds_return_t triggered = dds_set_guardcondition(handle_, true);
                if (triggered < 0)
                {
                    return DdsFailure(triggered, "dds_set_guardcondition");
                }
                return Result::Ok();
            }

            bool CycloneGuardCondition::TakeTrigger()
            {
                std::lock_guard<std::mutex> lock(state_->mutex);
                if (!state_->IsAliveLocked())
                {
                    return false;
                }
                bool triggered = false;
                if (dds_take_guardcondition(handle_, &triggered) < 0)
                {
                    return false;
                }
                return triggered;
            }

            bool CycloneGuardCondition::IsReadyLocked() const
            {
                bool triggered = false;
                if (dds_read_guardcondition(handle_, &triggered) < 0)
                {
                    return false;
                }
                return triggered;
            }

            void CycloneGuardCondition::ForgetWaitSet(CycloneWaitSet* wait_set) { UnregisterWaitSet(wait_set); }

        } // namespace cyclonedds
    } // namespace rmw
} // namespace astra
