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
#ifndef ASTRA_RMW_CYCLONEDDS_SRC_PARTICIPANT_HPP_
#define ASTRA_RMW_CYCLONEDDS_SRC_PARTICIPANT_HPP_

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

#include <dds/dds.h>

#include "astra/rmw/guard_condition.hpp"
#include "astra/rmw/participant.hpp"
#include "astra/rmw/publisher.hpp"
#include "astra/rmw/qos.hpp"
#include "astra/rmw/subscription.hpp"
#include "astra/rmw/types.hpp"
#include "astra/rmw/wait_set.hpp"
#include "astra/rmw_cyclonedds/detail/participant_state.hpp"

namespace astra
{
    namespace rmw
    {
        namespace cyclonedds
        {

            /// One DDS participant plus the entity factory of the backend.
            ///
            /// Destroying it deletes the DDS participant, which deletes every entity it
            /// created; the entities themselves stay safe to use (kNotInitialized) because
            /// they share ParticipantState with this object (docs/design/astra_rmw.md §5.2).
            class CycloneParticipant final : public Participant
            {
            public:
                explicit CycloneParticipant(std::shared_ptr<ParticipantState> state);
                ~CycloneParticipant() override;

                CycloneParticipant(const CycloneParticipant&) = delete;
                CycloneParticipant& operator=(const CycloneParticipant&) = delete;

                Result CreatePublisher(const std::string& topic, const std::string& type_name,
                                       const std::string& schema_hash, const Qos& qos,
                                       std::unique_ptr<Publisher>* out) override;

                Result CreateSubscription(const std::string& topic, const std::string& type_name,
                                          const std::string& schema_hash, const Qos& qos, std::size_t capacity,
                                          std::unique_ptr<Subscription>* out) override;

                Result CreateWaitSet(std::unique_ptr<WaitSet>* out) override;
                Result CreateGuardCondition(std::unique_ptr<GuardCondition>* out) override;
                Result GetTopicNamesAndTypes(std::vector<TopicNameAndType>* out) const override;
                const std::string& Domain() const override { return state_->domain; }

            private:
                /// Resolve (and cache) the one DDS topic entity of @p topic; caller holds @c mutex.
                Result GetOrCreateTopicLocked(const std::string& topic, const std::string& type_name,
                                              const std::string& schema_hash, dds_entity_t* out_topic);

                /// Empty identity fields and an invalid Qos are kInvalidArgument.
                static Result ValidateIdentity(const char* where, const std::string& topic,
                                               const std::string& type_name, const std::string& schema_hash,
                                               const Qos& qos);

                std::shared_ptr<ParticipantState> state_;
            };

        } // namespace cyclonedds
    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_CYCLONEDDS_SRC_PARTICIPANT_HPP_
