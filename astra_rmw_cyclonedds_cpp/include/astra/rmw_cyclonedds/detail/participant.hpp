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
#include "astra/rmw_cyclonedds/detail/typed_topic.hpp"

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
            class CycloneParticipant final : public Participant, public TypedParticipant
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

                // TypedParticipant: a topic whose DDS type is @p type instead of the envelope
                // (docs/design/astra_rmw_cyclonedds_cpp.md "typed topic"). Same errors as the
                // override above, plus kInvalidArgument when @p type carries no descriptor.
                Result CreateTypedPublisher(const std::string& topic, const DdsType& type, const Qos& qos,
                                            std::unique_ptr<Publisher>* out) override;
                Result CreateTypedSubscription(const std::string& topic, const DdsType& type, const Qos& qos,
                                               std::size_t capacity, std::unique_ptr<Subscription>* out) override;

                Result CreateWaitSet(std::unique_ptr<WaitSet>* out) override;
                Result CreateGuardCondition(std::unique_ptr<GuardCondition>* out) override;
                Result GetTopicNamesAndTypes(std::vector<TopicNameAndType>* out) const override;
                const std::string& Domain() const override { return state_->domain; }
                Result CountEndpoints(const std::string& topic, EndpointCounts* counts) const override;
                Result GetParticipants(std::vector<ParticipantInfo>* out) const override;
                Result GetEndpointInfo(const std::string& topic, std::vector<EndpointInfo>* out) const override;

            private:
                /// One publisher, on the envelope (\@p descriptor null) or on a real DDS type.
                ///
                /// @p name_suffix disambiguates a truncated DDS topic name; the envelope path
                /// passes its schema hash, the typed path the type name, because an IDL type
                /// carries no schema hash (docs/design/astra_rmw_cyclonedds_cpp.md "typed
                /// topic").
                Result CreatePublisherWith(const char* where, const std::string& topic, const std::string& type_name,
                                           const std::string& schema_hash, const std::string& name_suffix,
                                           const dds_topic_descriptor_t* descriptor, PayloadValidator validate,
                                           const Qos& qos, std::unique_ptr<Publisher>* out);

                /// The subscription counterpart of CreatePublisherWith().
                Result CreateSubscriptionWith(const char* where, const std::string& topic,
                                              const std::string& type_name, const std::string& schema_hash,
                                              const std::string& name_suffix, const dds_topic_descriptor_t* descriptor,
                                              PayloadValidator validate, const Qos& qos, std::size_t capacity,
                                              std::unique_ptr<Subscription>* out);

                /// Resolve (and cache) the one DDS topic entity of @p topic; caller holds @c mutex.
                ///
                /// @p descriptor is the real DDS type of the topic, or nullptr for the envelope.
                /// A name already cached with another type is kAlreadyExists.
                Result GetOrCreateTopicLocked(const std::string& topic, const std::string& name_suffix,
                                              const dds_topic_descriptor_t* descriptor, dds_entity_t* out_topic);

                /// Refresh the graph snapshot, creating the builtin readers on first use; caller
                /// holds @c mutex. The error text names the vendor call, not the public query, so a
                /// failure is locatable from the log alone.
                Result RefreshGraphLocked() const;

                /// The name the graph reports for @p topic: decoded back from its DDS name, so
                /// "vehicle/state" and "/vehicle/state" both match the one entry of the graph.
                /// kInvalidArgument (reported as @p where) for an empty or unusable name.
                static Result CanonicalTopicName(const char* where, const std::string& topic, std::string* out);

                /// Empty identity fields and an invalid Qos are kInvalidArgument.
                ///
                /// @p typed relaxes the schema hash requirement: a typed topic has no schema
                /// hash (its DDS type is the identity), and everything else is validated the
                /// same way on both paths.
                static Result ValidateIdentity(const char* where, const std::string& topic,
                                               const std::string& type_name, const std::string& schema_hash,
                                               const Qos& qos, bool typed);

                /// Write the business identity of the endpoint into @p qos (USER_DATA). When the
                /// identity has to be truncated, @p warning receives one line and the caller logs
                /// it after dropping @c mutex; caller holds @c mutex.
                Result ApplyIdentityLocked(const std::string& type_name, const std::string& schema_hash,
                                           dds_qos_t* qos, std::string* warning) const;

                std::shared_ptr<ParticipantState> state_;
            };

        } // namespace cyclonedds
    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_CYCLONEDDS_SRC_PARTICIPANT_HPP_