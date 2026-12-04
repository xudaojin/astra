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
#ifndef ASTRA_RMW_CYCLONEDDS_SRC_WAIT_SET_HPP_
#define ASTRA_RMW_CYCLONEDDS_SRC_WAIT_SET_HPP_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include <dds/dds.h>

#include "astra/rmw/types.hpp"
#include "astra/rmw/wait_set.hpp"
#include "astra/rmw_cyclonedds/detail/participant_state.hpp"
#include "astra/rmw_cyclonedds/detail/watched_entity.hpp"

namespace astra
{
    namespace rmw
    {
        namespace cyclonedds
        {

            /// Cyclone DDS wait set over a fixed set of entities.
            ///
            /// The DDS waitset is attached to itself so Wake() has something to set
            /// (dds_waitset_set_trigger); the self attachment is never counted as ready, so
            /// "woken without data" reports ready_count 0 (contract case g).
            class CycloneWaitSet final : public WaitSet
            {
            public:
                CycloneWaitSet(std::shared_ptr<ParticipantState> state, dds_entity_t waitset);
                ~CycloneWaitSet() override;

                CycloneWaitSet(const CycloneWaitSet&) = delete;
                CycloneWaitSet& operator=(const CycloneWaitSet&) = delete;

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
                dds_entity_t waitset_{DDS_ENTITY_NIL};
                std::vector<WatchedEntity*> registrations_;
                bool wake_pending_{false};
            };

        } // namespace cyclonedds
    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_CYCLONEDDS_SRC_WAIT_SET_HPP_
