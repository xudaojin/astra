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
#include "astra/rmw_fastrtps/detail/guard_condition.hpp"

#include <memory>
#include <mutex>
#include <utility>

#include "astra/rmw/types.hpp"
#include "astra/rmw_fastrtps/detail/dds_error.hpp"
#include "astra/rmw_fastrtps/detail/participant_state.hpp"

namespace astra
{
    namespace rmw
    {
        namespace fastrtps
        {

            FastddsGuardCondition::FastddsGuardCondition(
                std::shared_ptr<ParticipantState> state,
                std::unique_ptr<eprosima::fastdds::dds::GuardCondition> handle) :
                state_(std::move(state)), handle_(std::move(handle))
            {
            }

            FastddsGuardCondition::~FastddsGuardCondition()
            {
                std::lock_guard<std::mutex> lock(state_->mutex);
                // Detach from every wait set first: a wait set that still holds this pointer
                // while the object dies must never be reachable from a later readiness check.
                static_cast<void>(ForgetAllWaitSets());
            }

            Result FastddsGuardCondition::Trigger()
            {
                std::lock_guard<std::mutex> lock(state_->mutex);
                if (!state_->IsAliveLocked())
                {
                    return LocalFailure(ErrorCode::kNotInitialized, "GuardCondition::Trigger",
                                        "the participant is gone");
                }
                const DdsReturnCode code = handle_->set_trigger_value(true);
                if (code != DdsReturnCode::RETCODE_OK)
                {
                    return ReturnCodeFailure(code, "set_trigger_value");
                }
                return Result::Ok();
            }

            bool FastddsGuardCondition::TakeTrigger()
            {
                std::lock_guard<std::mutex> lock(state_->mutex);
                if (!state_->IsAliveLocked())
                {
                    return false;
                }
                const bool triggered = handle_->get_trigger_value();
                if (triggered)
                {
                    // Reading is not consuming: Fast DDS keeps the boolean set until it is
                    // cleared, so TakeTrigger() owes the reset (docs/design §3.3.6 #27).
                    static_cast<void>(handle_->set_trigger_value(false));
                }
                return triggered;
            }

            bool FastddsGuardCondition::IsReadyLocked() const { return handle_->get_trigger_value(); }

            void FastddsGuardCondition::ForgetWaitSet(FastddsWaitSet* wait_set) { UnregisterWaitSet(wait_set); }

        } // namespace fastrtps
    } // namespace rmw
} // namespace astra
