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
                if (state_->participant != DDS_ENTITY_NIL)
                {
                    static_cast<void>(dds_delete(state_->participant));
                    state_->participant = DDS_ENTITY_NIL;
                }
                state_->dds_topics.clear();
            }

            Result CycloneParticipant::ValidateIdentity(const char* where, const std::string& topic,
                                                        const std::string& type_name, const std::string& schema_hash,
                                                        const Qos& qos)
            {
                if (topic.empty())
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, where, "the topic name must not be empty");
                }
                if (type_name.empty())
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, where, "the type_name must not be empty");
                }
                if (schema_hash.empty())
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

            Result CycloneParticipant::GetOrCreateTopicLocked(const std::string& topic, const std::string& type_name,
                                                              const std::string& schema_hash, dds_entity_t* out_topic)
            {
                std::string dds_name;
                const Result encoded = EncodeTopicName(topic, schema_hash, &dds_name);
                if (!encoded)
                {
                    return encoded;
                }

                // The identity cache is the discovery view this backend can honestly offer
                // (docs/design/astra_rmw_cyclonedds_cpp.md §1.4): the most recent registration
                // of a user topic wins.
                TopicNameAndType entry;
                entry.name = topic;
                entry.type_name = type_name;
                entry.schema_hash = schema_hash;
                state_->topics[topic] = std::move(entry);

                const auto cached = state_->dds_topics.find(dds_name);
                if (cached != state_->dds_topics.end())
                {
                    *out_topic = cached->second;
                    return Result::Ok();
                }
                const dds_entity_t created = dds_create_topic(state_->participant, &astra_dds_WireMessage_desc,
                                                              dds_name.c_str(), nullptr, nullptr);
                if (created < 0)
                {
                    return DdsFailure(created, "dds_create_topic");
                }
                state_->dds_topics.emplace(dds_name, created);
                *out_topic = created;
                return Result::Ok();
            }

            Result CycloneParticipant::CreatePublisher(const std::string& topic, const std::string& type_name,
                                                       const std::string& schema_hash, const Qos& qos,
                                                       std::unique_ptr<Publisher>* out)
            {
                if (out == nullptr)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "Participant::CreatePublisher",
                                        "the publisher output is null");
                }
                out->reset();
                const Result valid =
                    ValidateIdentity("Participant::CreatePublisher", topic, type_name, schema_hash, qos);
                if (!valid)
                {
                    return valid;
                }

                std::lock_guard<std::mutex> lock(state_->mutex);
                if (!state_->IsAliveLocked())
                {
                    return LocalFailure(ErrorCode::kNotInitialized, "Participant::CreatePublisher",
                                        "the participant is gone");
                }

                dds_entity_t dds_topic = DDS_ENTITY_NIL;
                const Result topic_result = GetOrCreateTopicLocked(topic, type_name, schema_hash, &dds_topic);
                if (!topic_result)
                {
                    return topic_result;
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
                const dds_entity_t writer = dds_create_writer(state_->participant, dds_topic, writer_qos, nullptr);
                dds_delete_qos(writer_qos);
                if (writer < 0)
                {
                    return DdsFailure(writer, "dds_create_writer");
                }

                *out = std::make_unique<CyclonePublisher>(state_, topic, qos, writer);
                return Result::Ok();
            }

            Result CycloneParticipant::CreateSubscription(const std::string& topic, const std::string& type_name,
                                                          const std::string& schema_hash, const Qos& qos,
                                                          std::size_t capacity, std::unique_ptr<Subscription>* out)
            {
                if (out == nullptr)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "Participant::CreateSubscription",
                                        "the subscription output is null");
                }
                out->reset();
                const Result valid =
                    ValidateIdentity("Participant::CreateSubscription", topic, type_name, schema_hash, qos);
                if (!valid)
                {
                    return valid;
                }
                if (capacity == 0)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "Participant::CreateSubscription",
                                        "the sample capacity must be at least 1");
                }

                std::lock_guard<std::mutex> lock(state_->mutex);
                if (!state_->IsAliveLocked())
                {
                    return LocalFailure(ErrorCode::kNotInitialized, "Participant::CreateSubscription",
                                        "the participant is gone");
                }

                dds_entity_t dds_topic = DDS_ENTITY_NIL;
                const Result topic_result = GetOrCreateTopicLocked(topic, type_name, schema_hash, &dds_topic);
                if (!topic_result)
                {
                    return topic_result;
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
                const dds_entity_t reader = dds_create_reader(state_->participant, dds_topic, reader_qos, nullptr);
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
                                                             reader, read_condition);
                return Result::Ok();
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

            Result CycloneParticipant::GetTopicNamesAndTypes(std::vector<TopicNameAndType>* out) const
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
                out->clear();
                out->reserve(state_->topics.size());
                for (const auto& entry : state_->topics)
                {
                    out->push_back(entry.second);
                }
                return Result::Ok();
            }

        } // namespace cyclonedds
    } // namespace rmw
} // namespace astra
