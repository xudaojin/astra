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
#ifndef ASTRA_RMW_FASTRTPS_SRC_PARTICIPANT_HPP_
#define ASTRA_RMW_FASTRTPS_SRC_PARTICIPANT_HPP_

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

#include <fastdds/dds/domain/DomainParticipant.hpp>
#include <fastdds/dds/topic/Topic.hpp>

#include "astra/rmw/participant.hpp"
#include "astra/rmw/qos.hpp"
#include "astra/rmw/types.hpp"
#include "astra/rmw_fastrtps/detail/participant_state.hpp"
#include "astra/rmw_fastrtps/detail/schema_topic_data_type.hpp"

namespace astra
{
    namespace rmw
    {
        namespace fastrtps
        {

            /// Fast DDS domain participant: the object every entity of one context is
            /// created from.
            ///
            /// The DDS participant owns its publisher, subscriber and topics; destroying it
            /// (or the backend's Shutdown()) deletes them in one call, which is what keeps
            /// the "entity outlives participant" cases safe (docs/design §4.2).
            ///
            /// TypedParticipant is the second half: a topic whose DDS type is a real IDL type
            /// instead of the envelope (docs/design "typed topic"), reached through a
            /// dynamic_cast because astra_rmw::Participant is frozen per its ABI rules.
            class FastddsParticipant final : public Participant, public TypedParticipant
            {
            public:
                explicit FastddsParticipant(std::shared_ptr<ParticipantState> state);
                ~FastddsParticipant() override;

                FastddsParticipant(const FastddsParticipant&) = delete;
                FastddsParticipant& operator=(const FastddsParticipant&) = delete;

                Result CreatePublisher(const std::string& topic, const std::string& type_name,
                                       const std::string& schema_hash, const Qos& qos,
                                       std::unique_ptr<Publisher>* out) override;
                Result CreateSubscription(const std::string& topic, const std::string& type_name,
                                          const std::string& schema_hash, const Qos& qos, std::size_t capacity,
                                          std::unique_ptr<Subscription>* out) override;

                // TypedParticipant: a topic whose DDS type is @p type instead of the envelope
                // (docs/design "typed topic"). Same errors as the interface methods, plus
                // kInvalidArgument when @p type carries no schema table and kAlreadyExists when the
                // type name or the topic name is taken by another DDS type.
                Result CreateTypedPublisher(const std::string& topic, const DdsType& type, const Qos& qos,
                                            std::unique_ptr<Publisher>* out) override;
                Result CreateTypedSubscription(const std::string& topic, const DdsType& type, const Qos& qos,
                                               std::size_t capacity, std::unique_ptr<Subscription>* out) override;
                Result CreateWaitSet(std::unique_ptr<WaitSet>* out) override;
                Result CreateGuardCondition(std::unique_ptr<GuardCondition>* out) override;
                Result GetTopicNamesAndTypes(std::vector<TopicNameAndType>* out) const override;
                Result CountEndpoints(const std::string& topic, EndpointCounts* counts) const override;
                Result GetParticipants(std::vector<ParticipantInfo>* out) const override;
                Result GetEndpointInfo(const std::string& topic, std::vector<EndpointInfo>* out) const override;
                const std::string& Domain() const override;

            private:
                /// Reject an unusable topic identity or QoS before touching DDS.
                ///
                /// @p typed relaxes the schema hash requirement: a typed topic has no schema hash,
                /// its DDS type is the identity (docs/design "typed topic").
                static Result ValidateIdentity(const char* where, const std::string& topic,
                                               const std::string& type_name, const std::string& schema_hash,
                                               const Qos& qos, bool typed);

                /// Publish/subscribe on one topic, envelope (@p type null) or typed. One body for
                /// both, so the envelope path is the same code it always was.
                Result CreatePublisherWith(const char* where, const std::string& topic, const std::string& type_name,
                                           const std::string& schema_hash, const std::string& name_suffix,
                                           const DdsType* type, const Qos& qos, std::unique_ptr<Publisher>* out);
                Result CreateSubscriptionWith(const char* where, const std::string& topic,
                                              const std::string& type_name, const std::string& schema_hash,
                                              const std::string& name_suffix, const DdsType* type, const Qos& qos,
                                              std::size_t capacity, std::unique_ptr<Subscription>* out);

                /// Return the DDS topic for @p topic, creating it on first use. Caller holds
                /// ParticipantState::mutex.
                ///
                /// @param name_suffix what EncodeTopicName() appends for this path: the schema hash
                ///        of the envelope, the type name of a typed topic.
                /// @param dds_type_name DDS type the topic carries; the envelope type when empty.
                Result GetOrCreateTopicLocked(const std::string& topic, const std::string& name_suffix,
                                              const std::string& dds_type_name,
                                              eprosima::fastdds::dds::Topic** out_topic, std::string* out_dds_name);

                /// Register the SchemaTopicDataType of @p type on this participant, reusing the
                /// instance of an earlier call. Caller holds ParticipantState::mutex.
                ///
                /// Errors: kInvalidArgument when @p type carries no type name or no size bound;
                /// kAlreadyExists when the name is registered with another size bound.
                Result EnsureSchemaTypeLocked(const DdsType& type);

                /// Bring one topic name into the canonical user facing form the graph reports, so
                /// that "vehicle/state" and "/vehicle/state" address one topic.
                ///
                /// Errors: kInvalidArgument when @p topic is empty or names no topic of this
                /// wire protocol ("/", or nothing left after one leading '/').
                static Result CanonicalTopicName(const char* where, const std::string& topic, std::string* out);

                /// Register the envelope type on the DDS participant once. Caller holds the mutex.
                Result EnsureTypeRegisteredLocked();

                /// Lazily create the single DDS publisher / subscriber of this participant.
                Result EnsurePublisherLocked();
                Result EnsureSubscriberLocked();

                std::shared_ptr<ParticipantState> state_;
            };

        } // namespace fastrtps
    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_FASTRTPS_SRC_PARTICIPANT_HPP_
