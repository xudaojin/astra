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
#include "astra/rmw_fastrtps/detail/participant.hpp"

#include <cstddef>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include <fastdds/dds/core/condition/GuardCondition.hpp>
#include <fastdds/dds/core/condition/WaitSet.hpp>
#include <fastdds/dds/core/status/StatusMask.hpp>
#include <fastdds/dds/domain/DomainParticipant.hpp>
#include <fastdds/dds/domain/DomainParticipantFactory.hpp>
#include <fastdds/dds/publisher/Publisher.hpp>
#include <fastdds/dds/publisher/qos/DataWriterQos.hpp>
#include <fastdds/dds/subscriber/DataReader.hpp>
#include <fastdds/dds/subscriber/Subscriber.hpp>
#include <fastdds/dds/subscriber/qos/DataReaderQos.hpp>
#include <fastdds/dds/topic/Topic.hpp>
#include <fastdds/dds/topic/TypeSupport.hpp>

#include "astra/rmw/participant.hpp"
#include "astra/rmw/qos.hpp"
#include "astra/rmw/types.hpp"
#include "astra/rmw_fastrtps/detail/dds_error.hpp"
#include "astra/rmw_fastrtps/detail/endpoint_identity.hpp"
#include "astra/rmw_fastrtps/detail/graph_cache.hpp"
#include "astra/rmw_fastrtps/detail/guard_condition.hpp"
#include "astra/rmw_fastrtps/detail/participant_state.hpp"
#include "astra/rmw_fastrtps/detail/publisher.hpp"
#include "astra/rmw_fastrtps/detail/qos_mapping.hpp"
#include "astra/rmw_fastrtps/detail/schema_topic_data_type.hpp"
#include "astra/rmw_fastrtps/detail/subscription.hpp"
#include "astra/rmw_fastrtps/detail/topic_naming.hpp"
#include "astra/rmw_fastrtps/detail/wait_set.hpp"
#include "astra/rmw_fastrtps/detail/wire_message.hpp"

namespace astra
{
    namespace rmw
    {
        namespace fastrtps
        {

            using eprosima::fastdds::dds::DataReader;
            using eprosima::fastdds::dds::DataReaderQos;
            using eprosima::fastdds::dds::DataWriter;
            using eprosima::fastdds::dds::DataWriterQos;
            using eprosima::fastdds::dds::DomainParticipant;
            using eprosima::fastdds::dds::PublisherQos;
            using eprosima::fastdds::dds::StatusMask;
            using eprosima::fastdds::dds::SubscriberQos;
            using eprosima::fastdds::dds::Topic;
            using eprosima::fastdds::dds::TopicQos;
            using eprosima::fastdds::dds::TypeSupport;

            FastddsParticipant::FastddsParticipant(std::shared_ptr<ParticipantState> state) : state_(std::move(state))
            {
            }

            FastddsParticipant::~FastddsParticipant()
            {
                std::lock_guard<std::mutex> lock(state_->mutex);
                if (!state_->alive)
                {
                    // Shutdown() already tore the DDS participant down.
                    return;
                }
                state_->alive = false;
                if (state_->participant != nullptr)
                {
                    DetachGraphListener(state_->participant);
                    // Fast DDS does not announce a dispose on teardown, so the participants that
                    // discovered this one are told here instead (graph_cache.hpp).
                    AnnounceParticipantGone(state_->participant);
                    // Deletes every publisher, subscriber and topic it contains.
                    static_cast<void>(
                        eprosima::fastdds::dds::DomainParticipantFactory::get_instance()->delete_participant(
                            state_->participant));
                    state_->participant = nullptr;
                    // A shared domain receiver thread may still dispatch into the cache, so it
                    // is not freed here (graph_cache.hpp: RetireGraphCache()).
                    RetireGraphCache(state_->graph);
                }
                state_->publisher = nullptr;
                state_->subscriber = nullptr;
                state_->dds_topics.clear();
            }

            Result FastddsParticipant::ValidateIdentity(const char* where, const std::string& topic,
                                                        const std::string& type_name, const std::string& schema_hash,
                                                        const Qos& qos, bool typed)
            {
                if (topic.empty())
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, where, "the topic name must not be empty");
                }
                if (type_name.empty())
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, where, "the type_name must not be empty");
                }
                // The envelope carries the schema hash as its compatibility identity; a typed
                // topic does not have one -- its DDS type is the identity (docs/design "typed
                // topic").
                if (!typed && schema_hash.empty())
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, where, "the schema_hash must not be empty");
                }
                std::string reason;
                if (!IsValid(qos, &reason))
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, where, "invalid Qos: " + reason);
                }
                return Result::Ok();
            }

            Result FastddsParticipant::EnsureTypeRegisteredLocked()
            {
                if (state_->type_registered)
                {
                    return Result::Ok();
                }
                if (state_->participant == nullptr)
                {
                    return LocalFailure(ErrorCode::kNotInitialized, "register_type", "the DDS participant is gone");
                }
                TypeSupport support(new WireMessageType());
                const DdsReturnCode registered = state_->participant->register_type(support, kDdsTypeName);
                if (registered == DdsReturnCode::RETCODE_PRECONDITION_NOT_MET)
                {
                    // Another entity of this participant already registered the same name; the
                    // name is what matching uses, so this is the idempotent success path.
                    state_->type_registered = true;
                    return Result::Ok();
                }
                if (registered != DdsReturnCode::RETCODE_OK)
                {
                    return ReturnCodeFailure(registered, "register_type");
                }
                state_->type_registered = true;
                return Result::Ok();
            }

            Result FastddsParticipant::EnsurePublisherLocked()
            {
                if (state_->publisher != nullptr)
                {
                    return Result::Ok();
                }
                if (state_->participant == nullptr)
                {
                    return LocalFailure(ErrorCode::kNotInitialized, "create_publisher", "the DDS participant is gone");
                }
                state_->publisher = state_->participant->create_publisher(PublisherQos(), nullptr, StatusMask::none());
                if (state_->publisher == nullptr)
                {
                    return LocalFailure(ErrorCode::kBackendFailure, "create_publisher", "returned null");
                }
                return Result::Ok();
            }

            Result FastddsParticipant::EnsureSubscriberLocked()
            {
                if (state_->subscriber != nullptr)
                {
                    return Result::Ok();
                }
                if (state_->participant == nullptr)
                {
                    return LocalFailure(ErrorCode::kNotInitialized, "create_subscriber", "the DDS participant is gone");
                }
                state_->subscriber =
                    state_->participant->create_subscriber(SubscriberQos(), nullptr, StatusMask::none());
                if (state_->subscriber == nullptr)
                {
                    return LocalFailure(ErrorCode::kBackendFailure, "create_subscriber", "returned null");
                }
                return Result::Ok();
            }

            Result FastddsParticipant::GetOrCreateTopicLocked(const std::string& topic, const std::string& name_suffix,
                                                              const std::string& dds_type_name, Topic** out_topic,
                                                              std::string* out_dds_name)
            {
                // The DDS name keeps the naming rule of the envelope protocol for both paths
                // (docs/02-wire-protocol.md §3): a typed topic is a business topic too, and the
                // tools decode every astra__ name the same way.
                std::string dds_name;
                const Result encoded = EncodeTopicName(topic, name_suffix, &dds_name);
                if (!encoded)
                {
                    return encoded;
                }
                *out_dds_name = dds_name;

                const auto cached = state_->dds_topics.find(dds_name);
                if (cached != state_->dds_topics.end())
                {
                    if (cached->second.type_name != dds_type_name)
                    {
                        return LocalFailure(
                            ErrorCode::kAlreadyExists, "create_topic",
                            "topic '" + topic + "' already carries the DDS type '" + cached->second.type_name +
                                "' in this participant, so it cannot also carry '" + dds_type_name +
                                "' (docs/03-decisions.md D18: one topic name, one type)");
                    }
                    *out_topic = cached->second.entity;
                    return Result::Ok();
                }

                Topic* created = state_->participant->create_topic(dds_name, dds_type_name, TopicQos(), nullptr,
                                                                   StatusMask::none());
                if (created == nullptr)
                {
                    return LocalFailure(ErrorCode::kBackendFailure, "create_topic",
                                        "returned null for DDS topic '" + dds_name + "'");
                }
                state_->dds_topics.emplace(dds_name, ParticipantState::DdsTopic{created, dds_type_name});
                *out_topic = created;
                return Result::Ok();
            }

            Result FastddsParticipant::EnsureSchemaTypeLocked(const DdsType& type)
            {
                if (type.type_name.empty() || type.max_serialized_size == 0)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "register_type",
                                        "a typed topic needs a DDS type name and a size bound");
                }
                const auto cached = state_->schema_types.find(type.type_name);
                if (cached != state_->schema_types.end())
                {
                    if (cached->second->max_serialized_size() != type.max_serialized_size)
                    {
                        // One DDS type name, one schema table: two supports that disagree about the
                        // size of the same type would make the payload pool of a peer and the bytes
                        // of this one disagree about what a sample is (the Cyclone backend spells
                        // the same rule with its descriptor comparison).
                        return LocalFailure(ErrorCode::kAlreadyExists, "register_type",
                                            "the DDS type '" + type.type_name + "' is already registered in this "
                                            "participant with a size bound of " +
                                                std::to_string(cached->second->max_serialized_size()) +
                                                " bytes, so it cannot also carry a type of " +
                                                std::to_string(type.max_serialized_size) + " bytes");
                    }
                    return Result::Ok();
                }
                if (state_->participant == nullptr)
                {
                    return LocalFailure(ErrorCode::kNotInitialized, "register_type", "the DDS participant is gone");
                }
                // TypeSupport owns the instance from here on (its only raw-pointer constructor), so
                // the cache below holds a second reference to the same object, not a copy.
                TypeSupport support(new SchemaTopicDataType(type.type_name, type.max_serialized_size));
                const DdsReturnCode registered = state_->participant->register_type(support, type.type_name);
                if (registered == DdsReturnCode::RETCODE_PRECONDITION_NOT_MET)
                {
                    // Another entity of this participant registered the same name first; the name is
                    // what matching uses, so this is the idempotent success path (exactly like the
                    // envelope type of EnsureTypeRegisteredLocked()).
                    state_->schema_types.emplace(type.type_name, std::static_pointer_cast<SchemaTopicDataType>(support));
                    return Result::Ok();
                }
                if (registered != DdsReturnCode::RETCODE_OK)
                {
                    return ReturnCodeFailure(registered, "register_type");
                }
                state_->schema_types.emplace(type.type_name, std::static_pointer_cast<SchemaTopicDataType>(support));
                return Result::Ok();
            }

            Result FastddsParticipant::CreatePublisherWith(const char* where, const std::string& topic,
                                                           const std::string& type_name,
                                                           const std::string& schema_hash,
                                                           const std::string& name_suffix, const DdsType* type,
                                                           const Qos& qos, std::unique_ptr<Publisher>* out)
            {
                if (out == nullptr)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, where, "the publisher output is null");
                }
                out->reset();
                const Result valid = ValidateIdentity(where, topic, type_name, schema_hash, qos, type != nullptr);
                if (!valid)
                {
                    return valid;
                }

                std::lock_guard<std::mutex> lock(state_->mutex);
                if (!state_->IsAliveLocked())
                {
                    return LocalFailure(ErrorCode::kNotInitialized, where, "the participant is gone");
                }

                // The type of the topic is the one decision this whole file turns on: the envelope
                // registers the single wire type of docs/02-wire-protocol.md §2, a typed topic
                // registers the IDL type it carries (docs/design "typed topic").
                std::string dds_type_name(kDdsTypeName);
                if (type == nullptr)
                {
                    const Result registered = EnsureTypeRegisteredLocked();
                    if (!registered)
                    {
                        return registered;
                    }
                }
                else
                {
                    const Result registered = EnsureSchemaTypeLocked(*type);
                    if (!registered)
                    {
                        return registered;
                    }
                    dds_type_name = type->type_name;
                }

                Topic* dds_topic = nullptr;
                std::string dds_name;
                const Result topic_result =
                    GetOrCreateTopicLocked(topic, name_suffix, dds_type_name, &dds_topic, &dds_name);
                if (!topic_result)
                {
                    return topic_result;
                }
                const Result publisher_result = EnsurePublisherLocked();
                if (!publisher_result)
                {
                    return publisher_result;
                }

                DataWriterQos writer_qos;
                const Result mapped = MapQos(qos, &writer_qos);
                if (!mapped)
                {
                    return mapped;
                }
                if (type == nullptr)
                {
                    // The business identity travels in the standard USER_DATA policy: the DDS type
                    // of every endpoint of this protocol is the envelope type, so discovery has no
                    // other way to say which business type an endpoint carries (docs/design §3.6).
                    const Result identified =
                        ApplyEndpointIdentity(&writer_qos.user_data(), type_name, schema_hash, nullptr);
                    if (!identified)
                    {
                        return identified;
                    }
                }
                else
                {
                    // A typed topic carries the representation astra::typesupport::TypeSupport<T>
                    // produces -- XCDR1 -- and nothing else. Announcing only that representation is
                    // DDS's own negotiation (XTypes 1.2 Table 7.57): a peer that could write XCDR2
                    // then writes XCDR1, so the bytes that arrive are the bytes the user type
                    // support decodes. It is not a weaker check: the type is matched by name either
                    // way (docs/design "typed topic", XTypes 现状).
                    writer_qos.representation().m_value.clear();
                    writer_qos.representation().m_value.push_back(
                        eprosima::fastdds::dds::XCDR_DATA_REPRESENTATION);
                }
                DataWriter* writer =
                    state_->publisher->create_datawriter(dds_topic, writer_qos, nullptr, StatusMask::none());
                if (writer == nullptr)
                {
                    return LocalFailure(ErrorCode::kBackendFailure, "create_datawriter", "returned null");
                }

                GraphEndpoint entry;
                entry.guid = FormatGuid(writer->guid());
                entry.participant = FormatGuidPrefix(writer->guid());
                entry.is_publisher = true;
                static_cast<void>(DecodeTopicName(dds_name, &entry.topic));
                entry.dds_type_name = dds_type_name;
                if (type == nullptr)
                {
                    entry.type_name = type_name;
                    entry.schema_hash = schema_hash;
                }
                // A typed endpoint publishes no USER_DATA to the graph: its DDS type name is the
                // business identity (docs/design "typed topic").

                *out = std::make_unique<FastddsPublisher>(state_, topic, type_name, type != nullptr, qos, writer,
                                                          std::move(entry));
                return Result::Ok();
            }

            Result FastddsParticipant::CreatePublisher(const std::string& topic, const std::string& type_name,
                                                       const std::string& schema_hash, const Qos& qos,
                                                       std::unique_ptr<Publisher>* out)
            {
                return CreatePublisherWith("Participant::CreatePublisher", topic, type_name, schema_hash, schema_hash,
                                           nullptr, qos, out);
            }

            Result FastddsParticipant::CreateTypedPublisher(const std::string& topic, const DdsType& type,
                                                           const Qos& qos, std::unique_ptr<Publisher>* out)
            {
                if (type.type_name.empty() || type.max_serialized_size == 0)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "Participant::CreateTypedPublisher",
                                        "the type carries no schema table, so it has no typed topic; create the "
                                        "publisher through astra_rmw::Participant::CreatePublisher() instead");
                }
                return CreatePublisherWith("Participant::CreateTypedPublisher", topic, type.type_name, std::string(),
                                           type.type_name, &type, qos, out);
            }

            Result FastddsParticipant::CreateSubscriptionWith(const char* where, const std::string& topic,
                                                              const std::string& type_name,
                                                              const std::string& schema_hash,
                                                              const std::string& name_suffix, const DdsType* type,
                                                              const Qos& qos, std::size_t capacity,
                                                              std::unique_ptr<Subscription>* out)
            {
                if (out == nullptr)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, where, "the subscription output is null");
                }
                out->reset();
                const Result valid = ValidateIdentity(where, topic, type_name, schema_hash, qos, type != nullptr);
                if (!valid)
                {
                    return valid;
                }
                if (capacity == 0)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, where,
                                        "the sample capacity must be at least 1");
                }

                std::lock_guard<std::mutex> lock(state_->mutex);
                if (!state_->IsAliveLocked())
                {
                    return LocalFailure(ErrorCode::kNotInitialized, where, "the participant is gone");
                }

                // See CreatePublisherWith(): the type of the topic is the branch that matters.
                std::string dds_type_name(kDdsTypeName);
                if (type == nullptr)
                {
                    const Result registered = EnsureTypeRegisteredLocked();
                    if (!registered)
                    {
                        return registered;
                    }
                }
                else
                {
                    const Result registered = EnsureSchemaTypeLocked(*type);
                    if (!registered)
                    {
                        return registered;
                    }
                    dds_type_name = type->type_name;
                }

                Topic* dds_topic = nullptr;
                std::string dds_name;
                const Result topic_result =
                    GetOrCreateTopicLocked(topic, name_suffix, dds_type_name, &dds_topic, &dds_name);
                if (!topic_result)
                {
                    return topic_result;
                }
                const Result subscriber_result = EnsureSubscriberLocked();
                if (!subscriber_result)
                {
                    return subscriber_result;
                }

                DataReaderQos reader_qos;
                const Result mapped = MapReaderQos(qos, capacity, &reader_qos);
                if (!mapped)
                {
                    return mapped;
                }
                if (type == nullptr)
                {
                    const Result identified =
                        ApplyEndpointIdentity(&reader_qos.user_data(), type_name, schema_hash, nullptr);
                    if (!identified)
                    {
                        return identified;
                    }
                }
                else
                {
                    // The reader side of the same negotiation: announce XCDR1 only, which is what
                    // SchemaTopicDataType::deserialize() can hand to TypeSupport<T>.
                    // The reader side carries the policy inside its XTypes block, the writer side as
                    // a policy of its own (Fast DDS 2.14.7).
                    reader_qos.type_consistency().representation.m_value.clear();
                    reader_qos.type_consistency().representation.m_value.push_back(
                        eprosima::fastdds::dds::XCDR_DATA_REPRESENTATION);
                }
                DataReader* reader =
                    state_->subscriber->create_datareader(dds_topic, reader_qos, nullptr, StatusMask::none());
                if (reader == nullptr)
                {
                    return LocalFailure(ErrorCode::kBackendFailure, "create_datareader", "returned null");
                }

                // The status condition is what a wait set attaches to and what Take() polls:
                // only data_available may wake it, never an unrelated status change.
                const DdsReturnCode enabled =
                    reader->get_statuscondition().set_enabled_statuses(StatusMask::data_available());
                if (enabled != DdsReturnCode::RETCODE_OK)
                {
                    static_cast<void>(state_->subscriber->delete_datareader(reader));
                    return ReturnCodeFailure(enabled, "set_enabled_statuses");
                }

                GraphEndpoint entry;
                entry.guid = FormatGuid(reader->guid());
                entry.participant = FormatGuidPrefix(reader->guid());
                entry.is_publisher = false;
                static_cast<void>(DecodeTopicName(dds_name, &entry.topic));
                entry.dds_type_name = dds_type_name;
                if (type == nullptr)
                {
                    entry.type_name = type_name;
                    entry.schema_hash = schema_hash;
                }

                *out = std::make_unique<FastddsSubscription>(state_, topic, type_name, schema_hash, type != nullptr,
                                                             qos, capacity, reader, std::move(entry));
                return Result::Ok();
            }

            Result FastddsParticipant::CreateSubscription(const std::string& topic, const std::string& type_name,
                                                          const std::string& schema_hash, const Qos& qos,
                                                          std::size_t capacity, std::unique_ptr<Subscription>* out)
            {
                return CreateSubscriptionWith("Participant::CreateSubscription", topic, type_name, schema_hash,
                                              schema_hash, nullptr, qos, capacity, out);
            }

            Result FastddsParticipant::CreateTypedSubscription(const std::string& topic, const DdsType& type,
                                                               const Qos& qos, std::size_t capacity,
                                                               std::unique_ptr<Subscription>* out)
            {
                if (type.type_name.empty() || type.max_serialized_size == 0)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "Participant::CreateTypedSubscription",
                                        "the type carries no schema table, so it has no typed topic; create the "
                                        "subscription through astra_rmw::Participant::CreateSubscription() instead");
                }
                return CreateSubscriptionWith("Participant::CreateTypedSubscription", topic, type.type_name,
                                              std::string(), type.type_name, &type, qos, capacity, out);
            }

            Result FastddsParticipant::CreateWaitSet(std::unique_ptr<WaitSet>* out)
            {
                if (out == nullptr)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "Participant::CreateWaitSet",
                                        "the wait set output is null");
                }
                out->reset();

                std::lock_guard<std::mutex> lock(state_->mutex);
                if (!state_->IsAliveLocked())
                {
                    return LocalFailure(ErrorCode::kNotInitialized, "Participant::CreateWaitSet",
                                        "the participant is gone");
                }

                // Fast DDS WaitSet and GuardCondition are participant independent objects with
                // public constructors (docs/design §3.3.2 #8/#9); the state pointer is what
                // ties their lifetime to the participant.
                std::unique_ptr<eprosima::fastdds::dds::WaitSet> waitset(new eprosima::fastdds::dds::WaitSet());
                std::unique_ptr<eprosima::fastdds::dds::GuardCondition> wake_condition(
                    new eprosima::fastdds::dds::GuardCondition());
                auto created = std::make_unique<FastddsWaitSet>(state_, std::move(waitset), std::move(wake_condition));
                const Result initialized = created->Initialize();
                if (!initialized)
                {
                    return initialized;
                }
                *out = std::move(created);
                return Result::Ok();
            }

            Result FastddsParticipant::CreateGuardCondition(std::unique_ptr<GuardCondition>* out)
            {
                if (out == nullptr)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "Participant::CreateGuardCondition",
                                        "the guard condition output is null");
                }
                out->reset();

                std::lock_guard<std::mutex> lock(state_->mutex);
                if (!state_->IsAliveLocked())
                {
                    return LocalFailure(ErrorCode::kNotInitialized, "Participant::CreateGuardCondition",
                                        "the participant is gone");
                }

                std::unique_ptr<eprosima::fastdds::dds::GuardCondition> handle(
                    new eprosima::fastdds::dds::GuardCondition());
                *out = std::make_unique<FastddsGuardCondition>(state_, std::move(handle));
                return Result::Ok();
            }

            Result FastddsParticipant::CanonicalTopicName(const char* where, const std::string& topic,
                                                          std::string* out)
            {
                if (topic.empty())
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, where, "the topic name must not be empty");
                }
                // The graph reports the decoded DDS name, so a lookup has to compare in that form:
                // "vehicle/state" and "/vehicle/state" are one topic.
                std::string dds_name;
                if (!EncodeTopicName(topic, std::string(), &dds_name) || !DecodeTopicName(dds_name, out))
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, where,
                                        "the topic name '" + topic + "' names no topic of this wire protocol");
                }
                return Result::Ok();
            }

            Result FastddsParticipant::GetTopicNamesAndTypes(std::vector<TopicNameAndType>* out) const
            {
                if (out == nullptr)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "Participant::GetTopicNamesAndTypes",
                                        "the topic list output is null");
                }
                std::lock_guard<std::mutex> lock(state_->mutex);
                if (!state_->IsAliveLocked())
                {
                    return LocalFailure(ErrorCode::kNotInitialized, "Participant::GetTopicNamesAndTypes",
                                        "the participant is gone");
                }
                *out = state_->graph->Topics();
                return Result::Ok();
            }

            Result FastddsParticipant::CountEndpoints(const std::string& topic, EndpointCounts* counts) const
            {
                if (counts == nullptr)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "Participant::CountEndpoints",
                                        "the counts output is null");
                }
                *counts = EndpointCounts{};
                std::string canonical;
                const Result named = CanonicalTopicName("Participant::CountEndpoints", topic, &canonical);
                if (!named)
                {
                    return named;
                }
                std::lock_guard<std::mutex> lock(state_->mutex);
                if (!state_->IsAliveLocked())
                {
                    return LocalFailure(ErrorCode::kNotInitialized, "Participant::CountEndpoints",
                                        "the participant is gone");
                }
                *counts = state_->graph->Count(canonical);
                return Result::Ok();
            }

            Result FastddsParticipant::GetParticipants(std::vector<ParticipantInfo>* out) const
            {
                if (out == nullptr)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "Participant::GetParticipants",
                                        "the participant list output is null");
                }
                std::lock_guard<std::mutex> lock(state_->mutex);
                if (!state_->IsAliveLocked())
                {
                    return LocalFailure(ErrorCode::kNotInitialized, "Participant::GetParticipants",
                                        "the participant is gone");
                }
                *out = state_->graph->Participants();
                return Result::Ok();
            }

            Result FastddsParticipant::GetEndpointInfo(const std::string& topic, std::vector<EndpointInfo>* out) const
            {
                if (out == nullptr)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "Participant::GetEndpointInfo",
                                        "the endpoint list output is null");
                }
                std::string canonical;
                const Result named = CanonicalTopicName("Participant::GetEndpointInfo", topic, &canonical);
                if (!named)
                {
                    return named;
                }
                std::lock_guard<std::mutex> lock(state_->mutex);
                if (!state_->IsAliveLocked())
                {
                    return LocalFailure(ErrorCode::kNotInitialized, "Participant::GetEndpointInfo",
                                        "the participant is gone");
                }
                *out = state_->graph->Endpoints(canonical);
                return Result::Ok();
            }

            const std::string& FastddsParticipant::Domain() const { return state_->domain; }

        } // namespace fastrtps
    } // namespace rmw
} // namespace astra
