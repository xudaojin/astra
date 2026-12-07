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
#include "astra/rmw_cyclonedds/detail/participant.hpp"

#include <cstddef>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include <dds/dds.h>

#include "astra/rmw/participant.hpp"
#include "astra/rmw/qos.hpp"
#include "astra/rmw/types.hpp"
#include "astra/rmw_cyclonedds/backend.hpp"
#include "astra/rmw_cyclonedds/detail/dds_error.hpp"
#include "astra/rmw_cyclonedds/detail/endpoint_identity.hpp"
#include "astra/rmw_cyclonedds/detail/graph_query.hpp"
#include "astra/rmw_cyclonedds/detail/guard_condition.hpp"
#include "astra/rmw_cyclonedds/detail/participant_state.hpp"
#include "astra/rmw_cyclonedds/detail/publisher.hpp"
#include "astra/rmw_cyclonedds/detail/qos_mapping.hpp"
#include "astra/rmw_cyclonedds/detail/subscription.hpp"
#include "astra/rmw_cyclonedds/detail/topic_naming.hpp"
#include "astra/rmw_cyclonedds/detail/wait_set.hpp"
#include "astra/rmw_cyclonedds/detail/wire_codec.hpp"

namespace astra
{
    namespace rmw
    {
        namespace cyclonedds
        {
            namespace
            {

                constexpr int kLevelWarning = 2;
                /// How a topic type is named in a diagnostic: the DDS type of a typed topic, the
                /// envelope type otherwise.
                std::string DescribeTopicType(const dds_topic_descriptor_t* descriptor)
                {
                    const char* name =
                        descriptor == nullptr ? astra_dds_WireMessage_desc.m_typename : descriptor->m_typename;
                    return std::string("the DDS type '") + (name == nullptr ? "?" : name) + "'";
                }
                /// Dedupe key of the one truncation warning this participant reports.
                constexpr char kIdentityTruncationWarning[] = "endpoint_identity_truncated";

            } // namespace

            CycloneParticipant::CycloneParticipant(std::shared_ptr<ParticipantState> state) : state_(std::move(state))
            {
            }

            CycloneParticipant::~CycloneParticipant()
            {
                std::lock_guard<std::mutex> lock(state_->mutex);
                if (!state_->alive)
                {
                    // Shutdown() already tore the DDS participant down.
                    return;
                }
                state_->alive = false;
                if (state_->graph)
                {
                    // The builtin readers are children of the participant: drop them while it still
                    // exists, or their handles would already be invalid on delete.
                    state_->graph->ReleaseLocked();
                }
                if (state_->participant != DDS_ENTITY_NIL)
                {
                    static_cast<void>(dds_delete(state_->participant));
                    state_->participant = DDS_ENTITY_NIL;
                }
                state_->dds_topics.clear();
            }

            Result CycloneParticipant::ApplyIdentityLocked(const std::string& type_name, const std::string& schema_hash,
                                                           dds_qos_t* qos, std::string* warning) const
            {
                bool truncated = false;
                const Result applied = ApplyEndpointIdentity(qos, type_name, schema_hash, &truncated);
                if (!applied || !truncated || warning == nullptr)
                {
                    return applied;
                }
                // Truncation is what a caller must not hit silently: the graph would show a type name
                // that is not the whole one. Reported once per participant, through the sink.
                if (state_->MarkWarningLocked(kIdentityTruncationWarning))
                {
                    *warning = ErrorText("the endpoint identity of '" + type_name + "' exceeds " +
                                         std::to_string(kMaxEndpointIdentityLength) +
                                         " bytes of DDS USER_DATA and was truncated; the graph query will report "
                                         "the shortened type name");
                }
                return Result::Ok();
            }

            Result CycloneParticipant::ValidateIdentity(const char* where, const std::string& topic,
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
                // topic does not have one -- its DDS type (XTypes) is the identity, which is
                // what S4 replaces the schema hash with (docs/07-idl-first-roadmap.md S4).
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

            Result CycloneParticipant::GetOrCreateTopicLocked(const std::string& topic, const std::string& name_suffix,
                                                              const dds_topic_descriptor_t* descriptor,
                                                              dds_entity_t* out_topic)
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

                const auto cached = state_->dds_topics.find(dds_name);
                if (cached != state_->dds_topics.end())
                {
                    if (cached->second.descriptor != descriptor)
                    {
                        return LocalFailure(ErrorCode::kAlreadyExists, "dds_create_topic",
                                            "topic '" + topic + "' already carries " +
                                                DescribeTopicType(cached->second.descriptor) + " in this participant, so it "
                                                "cannot also carry " + DescribeTopicType(descriptor) +
                                                " (docs/03-decisions.md D18: one topic name, one type)");
                    }
                    *out_topic = cached->second.entity;
                    return Result::Ok();
                }
                // A typed topic is created from the idlc descriptor, which is what gives the DDS
                // graph the business type name instead of the envelope type; without one the
                // single wire type of the envelope protocol is used, unchanged.
                const dds_topic_descriptor_t* dds_descriptor =
                    descriptor == nullptr ? &astra_dds_WireMessage_desc : descriptor;
                const dds_entity_t created =
                    dds_create_topic(state_->participant, dds_descriptor, dds_name.c_str(), nullptr, nullptr);
                if (created < 0)
                {
                    return DdsFailure(created, "dds_create_topic");
                }
                state_->dds_topics.emplace(dds_name, ParticipantState::DdsTopic{created, descriptor});
                *out_topic = created;
                return Result::Ok();
            }

            Result CycloneParticipant::CreatePublisherWith(const char* where, const std::string& topic,
                                                           const std::string& type_name,
                                                           const std::string& schema_hash,
                                                           const std::string& name_suffix,
                                                           const dds_topic_descriptor_t* descriptor,
                                                           PayloadValidator validate, const Qos& qos,
                                                           std::unique_ptr<Publisher>* out)
            {
                if (out == nullptr)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, where, "the publisher output is null");
                }
                out->reset();
                const Result valid = ValidateIdentity(where, topic, type_name, schema_hash, qos, descriptor != nullptr);
                if (!valid)
                {
                    return valid;
                }

                std::string warning;
                {
                    std::lock_guard<std::mutex> lock(state_->mutex);
                    if (!state_->IsAliveLocked())
                    {
                        return LocalFailure(ErrorCode::kNotInitialized, where, "the participant is gone");
                    }

                    dds_entity_t dds_topic = DDS_ENTITY_NIL;
                    const Result topic_result = GetOrCreateTopicLocked(topic, name_suffix, descriptor, &dds_topic);
                    if (!topic_result)
                    {
                        return topic_result;
                    }

                    std::unique_ptr<TypedCodec> codec;
                    if (descriptor != nullptr)
                    {
                        std::string detail;
                        codec = TypedCodec::Create(descriptor, std::move(validate), &detail);
                        if (codec == nullptr)
                        {
                            return LocalFailure(ErrorCode::kInvalidArgument, where, detail);
                        }
                    }

                    dds_qos_t* writer_qos = dds_create_qos();
                    if (writer_qos == nullptr)
                    {
                        return LocalFailure(ErrorCode::kBackendFailure, "dds_create_qos failed",
                                            "allocating the writer QoS failed");
                    }
                    const Result mapped = MapQos(qos, writer_qos);
                    if (!mapped)
                    {
                        dds_delete_qos(writer_qos);
                        return mapped;
                    }
                    // The envelope has to carry the business identity, because every sample of
                    // every type looks alike on the wire. A typed topic does not: the DDS type
                    // name is the business type name, so the endpoint publishes no USER_DATA at
                    // all and the graph reads the type from DDS itself (the payoff of D18, see
                    // docs/design/astra_rmw_cyclonedds_cpp.md "typed topic").
                    if (descriptor == nullptr)
                    {
                        const Result identity = ApplyIdentityLocked(type_name, schema_hash, writer_qos, &warning);
                        if (!identity)
                        {
                            dds_delete_qos(writer_qos);
                            return identity;
                        }
                    }
                    const dds_entity_t writer =
                        dds_create_writer(state_->participant, dds_topic, writer_qos, nullptr);
                    dds_delete_qos(writer_qos);
                    if (writer < 0)
                    {
                        return DdsFailure(writer, "dds_create_writer");
                    }

                    *out = std::make_unique<CyclonePublisher>(state_, topic, type_name, qos, writer,
                                                              std::move(codec));
                }
                if (!warning.empty())
                {
                    state_->Log(kLevelWarning, warning);
                }
                return Result::Ok();
            }

            Result CycloneParticipant::CreatePublisher(const std::string& topic, const std::string& type_name,
                                                       const std::string& schema_hash, const Qos& qos,
                                                       std::unique_ptr<Publisher>* out)
            {
                // The envelope path never decodes caller bytes through the CDR reader, so it
                // carries no payload validator.
                return CreatePublisherWith("Participant::CreatePublisher", topic, type_name, schema_hash, schema_hash,
                                           nullptr, PayloadValidator(), qos, out);
            }

            Result CycloneParticipant::CreateTypedPublisher(const std::string& topic, const DdsType& type,
                                                            const Qos& qos, std::unique_ptr<Publisher>* out)
            {
                if (type.descriptor == nullptr)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "Participant::CreateTypedPublisher",
                                        "the type carries no DDS descriptor, so it has no typed topic; create the "
                                        "publisher through astra_rmw::Participant::CreatePublisher() instead");
                }
                // Fail closed: without the type's own bounded decoder there is no safe way to
                // hand caller supplied bytes to Cyclone's CDR reader (docs/.../astra_rmw_cyclonedds_cpp.md
                // 3.7). A subscription does not need one: Take() never decodes caller bytes.
                if (!type.validate)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "Participant::CreateTypedPublisher",
                                        "the type support of '" + type.type_name +
                                            "' offers no bounded decoder, so a payload could not be validated "
                                            "before Cyclone's CDR reader sees it; build the type from "
                                            "astra::typesupport::TypeSupport<T>");
                }
                return CreatePublisherWith("Participant::CreateTypedPublisher", topic, type.type_name, std::string(),
                                           type.type_name, type.descriptor, type.validate, qos, out);
            }

            Result CycloneParticipant::CreateSubscriptionWith(const char* where, const std::string& topic,
                                                              const std::string& type_name,
                                                              const std::string& schema_hash,
                                                              const std::string& name_suffix,
                                                              const dds_topic_descriptor_t* descriptor,
                                                              PayloadValidator validate, const Qos& qos,
                                                              std::size_t capacity,
                                                              std::unique_ptr<Subscription>* out)
            {
                if (out == nullptr)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, where, "the subscription output is null");
                }
                out->reset();
                const Result valid = ValidateIdentity(where, topic, type_name, schema_hash, qos, descriptor != nullptr);
                if (!valid)
                {
                    return valid;
                }
                if (capacity == 0)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, where,
                                        "the sample capacity must be at least 1");
                }

                std::string warning;
                {
                    std::lock_guard<std::mutex> lock(state_->mutex);
                    if (!state_->IsAliveLocked())
                    {
                        return LocalFailure(ErrorCode::kNotInitialized, where, "the participant is gone");
                    }

                    dds_entity_t dds_topic = DDS_ENTITY_NIL;
                    const Result topic_result = GetOrCreateTopicLocked(topic, name_suffix, descriptor, &dds_topic);
                    if (!topic_result)
                    {
                        return topic_result;
                    }

                    std::unique_ptr<TypedCodec> codec;
                    if (descriptor != nullptr)
                    {
                        std::string detail;
                        codec = TypedCodec::Create(descriptor, std::move(validate), &detail);
                        if (codec == nullptr)
                        {
                            return LocalFailure(ErrorCode::kInvalidArgument, where, detail);
                        }
                    }

                    dds_qos_t* reader_qos = dds_create_qos();
                    if (reader_qos == nullptr)
                    {
                        return LocalFailure(ErrorCode::kBackendFailure, "dds_create_qos failed",
                                            "allocating the reader QoS failed");
                    }
                    const Result mapped = MapReaderQos(qos, capacity, reader_qos);
                    if (!mapped)
                    {
                        dds_delete_qos(reader_qos);
                        return mapped;
                    }
                    if (descriptor == nullptr)
                    {
                        const Result identity = ApplyIdentityLocked(type_name, schema_hash, reader_qos, &warning);
                        if (!identity)
                        {
                            dds_delete_qos(reader_qos);
                            return identity;
                        }
                    }
                    const dds_entity_t reader =
                        dds_create_reader(state_->participant, dds_topic, reader_qos, nullptr);
                    dds_delete_qos(reader_qos);
                    if (reader < 0)
                    {
                        return DdsFailure(reader, "dds_create_reader");
                    }

                    // The read condition is what a wait set attaches to and what Take() drains: its
                    // trigger means "data available", never "some status changed".
                    const dds_entity_t read_condition = dds_create_readcondition(
                        reader, DDS_ANY_SAMPLE_STATE | DDS_ANY_VIEW_STATE | DDS_ANY_INSTANCE_STATE);
                    if (read_condition < 0)
                    {
                        static_cast<void>(dds_delete(reader));
                        return DdsFailure(read_condition, "dds_create_readcondition");
                    }

                    *out = std::make_unique<CycloneSubscription>(state_, topic, type_name, schema_hash, qos, capacity,
                                                                 reader, read_condition, std::move(codec));
                }
                if (!warning.empty())
                {
                    state_->Log(kLevelWarning, warning);
                }
                return Result::Ok();
            }

            Result CycloneParticipant::CreateSubscription(const std::string& topic, const std::string& type_name,
                                                          const std::string& schema_hash, const Qos& qos,
                                                          std::size_t capacity, std::unique_ptr<Subscription>* out)
            {
                return CreateSubscriptionWith("Participant::CreateSubscription", topic, type_name, schema_hash,
                                              schema_hash, nullptr, PayloadValidator(), qos, capacity, out);
            }

            Result CycloneParticipant::CreateTypedSubscription(const std::string& topic, const DdsType& type,
                                                               const Qos& qos, std::size_t capacity,
                                                               std::unique_ptr<Subscription>* out)
            {
                if (type.descriptor == nullptr)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "Participant::CreateTypedSubscription",
                                        "the type carries no DDS descriptor, so it has no typed topic; create the "
                                        "subscription through astra_rmw::Participant::CreateSubscription() instead");
                }
                return CreateSubscriptionWith("Participant::CreateTypedSubscription", topic, type.type_name,
                                              std::string(), type.type_name, type.descriptor, type.validate, qos, capacity, out);
            }

            Result CycloneParticipant::CreateWaitSet(std::unique_ptr<WaitSet>* out)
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

                const dds_entity_t waitset = dds_create_waitset(state_->participant);
                if (waitset < 0)
                {
                    return DdsFailure(waitset, "dds_create_waitset");
                }
                // Attaching the waitset to itself gives Wake() a trigger to set without
                // inventing a second entity; the wait set never counts itself as ready.
                const dds_return_t attached = dds_waitset_attach(waitset, waitset, 0);
                if (attached < 0)
                {
                    static_cast<void>(dds_delete(waitset));
                    return DdsFailure(attached, "dds_waitset_attach");
                }

                *out = std::make_unique<CycloneWaitSet>(state_, waitset);
                return Result::Ok();
            }

            Result CycloneParticipant::CreateGuardCondition(std::unique_ptr<GuardCondition>* out)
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

                const dds_entity_t handle = dds_create_guardcondition(state_->participant);
                if (handle < 0)
                {
                    return DdsFailure(handle, "dds_create_guardcondition");
                }
                *out = std::make_unique<CycloneGuardCondition>(state_, handle);
                return Result::Ok();
            }

            Result CycloneParticipant::RefreshGraphLocked() const
            {
                if (!state_->graph)
                {
                    state_->graph = std::make_unique<GraphQuery>();
                }
                return state_->graph->RefreshLocked(state_->participant);
            }

            Result CycloneParticipant::CanonicalTopicName(const char* where, const std::string& topic, std::string* out)
            {
                if (topic.empty())
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, where, "the topic name must not be empty");
                }
                // The graph reports the decoded DDS name, so a lookup has to compare in that form:
                // "vehicle/state" and "/vehicle/state" are one topic.
                std::string dds_name;
                const Result encoded = EncodeTopicName(topic, std::string(), &dds_name);
                if (!encoded)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, where,
                                        "the topic name '" + topic + "' names no topic of this wire protocol");
                }
                const Result decoded = DecodeTopicName(dds_name, out);
                if (!decoded)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, where,
                                        "the topic name '" + topic + "' names no topic of this wire protocol");
                }
                return Result::Ok();
            }

            Result CycloneParticipant::GetTopicNamesAndTypes(std::vector<TopicNameAndType>* out) const
            {
                if (out == nullptr)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "Participant::GetTopicNamesAndTypes",
                                        "the topic list output is null");
                }
                out->clear();
                std::lock_guard<std::mutex> lock(state_->mutex);
                if (!state_->IsAliveLocked())
                {
                    return LocalFailure(ErrorCode::kNotInitialized, "Participant::GetTopicNamesAndTypes",
                                        "the participant is gone");
                }
                const Result refreshed = RefreshGraphLocked();
                if (!refreshed)
                {
                    return refreshed;
                }
                const std::vector<GraphTopic>& topics = state_->graph->TopicsLocked();
                out->reserve(topics.size());
                for (const GraphTopic& topic : topics)
                {
                    out->push_back(TopicNameAndType{topic.name, topic.type_name, topic.schema_hash});
                }
                return Result::Ok();
            }

            Result CycloneParticipant::CountEndpoints(const std::string& topic, EndpointCounts* counts) const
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
                const Result refreshed = RefreshGraphLocked();
                if (!refreshed)
                {
                    return refreshed;
                }
                for (const GraphTopic& entry : state_->graph->TopicsLocked())
                {
                    if (entry.name == canonical)
                    {
                        *counts = entry.counts;
                        break;
                    }
                }
                return Result::Ok();
            }

            Result CycloneParticipant::GetParticipants(std::vector<ParticipantInfo>* out) const
            {
                if (out == nullptr)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "Participant::GetParticipants",
                                        "the participant list output is null");
                }
                out->clear();
                std::lock_guard<std::mutex> lock(state_->mutex);
                if (!state_->IsAliveLocked())
                {
                    return LocalFailure(ErrorCode::kNotInitialized, "Participant::GetParticipants",
                                        "the participant is gone");
                }
                const Result refreshed = RefreshGraphLocked();
                if (!refreshed)
                {
                    return refreshed;
                }
                const std::vector<std::string>& guids = state_->graph->ParticipantsLocked();
                out->reserve(guids.size());
                for (const std::string& guid : guids)
                {
                    out->push_back(ParticipantInfo{guid});
                }
                return Result::Ok();
            }

            Result CycloneParticipant::GetEndpointInfo(const std::string& topic, std::vector<EndpointInfo>* out) const
            {
                if (out == nullptr)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "Participant::GetEndpointInfo",
                                        "the endpoint list output is null");
                }
                out->clear();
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
                const Result refreshed = RefreshGraphLocked();
                if (!refreshed)
                {
                    return refreshed;
                }
                for (const GraphEndpoint& endpoint : state_->graph->EndpointsLocked())
                {
                    if (endpoint.topic_name != canonical)
                    {
                        continue;
                    }
                    EndpointInfo info = endpoint.info;
                    if (info.type_name.empty() && endpoint.dds_type_name != astra_dds_WireMessage_desc.m_typename)
                    {
                        // A typed topic: the DDS type of the endpoint IS the business type, so
                        // there is no endpoint identity in USER_DATA to read and none is needed
                        // (docs/design/astra_rmw_cyclonedds_cpp.md "typed topic"). An endpoint
                        // of the envelope type keeps reporting an empty name, exactly as before.
                        info.type_name = endpoint.dds_type_name;
                    }
                    out->push_back(std::move(info));
                }
                return Result::Ok();
            }


        } // namespace cyclonedds
    } // namespace rmw
} // namespace astra