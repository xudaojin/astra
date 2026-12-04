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
#include "astra/rmw_fastrtps/detail/guard_condition.hpp"
#include "astra/rmw_fastrtps/detail/participant_state.hpp"
#include "astra/rmw_fastrtps/detail/publisher.hpp"
#include "astra/rmw_fastrtps/detail/qos_mapping.hpp"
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
                    // Deletes every publisher, subscriber and topic it contains.
                    static_cast<void>(
                        eprosima::fastdds::dds::DomainParticipantFactory::get_instance()->delete_participant(
                            state_->participant));
                    state_->participant = nullptr;
                }
                state_->publisher = nullptr;
                state_->subscriber = nullptr;
                state_->dds_topics.clear();
            }

            Result FastddsParticipant::ValidateIdentity(const char* where, const std::string& topic,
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

            Result FastddsParticipant::GetOrCreateTopicLocked(const std::string& topic, const std::string& type_name,
                                                              const std::string& schema_hash, Topic** out_topic)
            {
                std::string dds_name;
                const Result encoded = EncodeTopicName(topic, schema_hash, &dds_name);
                if (!encoded)
                {
                    return encoded;
                }

                // The identity cache is the discovery view this backend can honestly offer
                // (docs/design §1.4): the most recent registration of a user topic wins.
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

                const Result registered = EnsureTypeRegisteredLocked();
                if (!registered)
                {
                    return registered;
                }
                Topic* created =
                    state_->participant->create_topic(dds_name, kDdsTypeName, TopicQos(), nullptr, StatusMask::none());
                if (created == nullptr)
                {
                    return LocalFailure(ErrorCode::kBackendFailure, "create_topic",
                                        "returned null for DDS topic '" + dds_name + "'");
                }
                state_->dds_topics.emplace(dds_name, created);
                *out_topic = created;
                return Result::Ok();
            }

            Result FastddsParticipant::CreatePublisher(const std::string& topic, const std::string& type_name,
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

                Topic* dds_topic = nullptr;
                const Result topic_result = GetOrCreateTopicLocked(topic, type_name, schema_hash, &dds_topic);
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
                DataWriter* writer =
                    state_->publisher->create_datawriter(dds_topic, writer_qos, nullptr, StatusMask::none());
                if (writer == nullptr)
                {
                    return LocalFailure(ErrorCode::kBackendFailure, "create_datawriter", "returned null");
                }

                *out = std::make_unique<FastddsPublisher>(state_, topic, qos, writer);
                return Result::Ok();
            }

            Result FastddsParticipant::CreateSubscription(const std::string& topic, const std::string& type_name,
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

                Topic* dds_topic = nullptr;
                const Result topic_result = GetOrCreateTopicLocked(topic, type_name, schema_hash, &dds_topic);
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

                *out =
                    std::make_unique<FastddsSubscription>(state_, topic, type_name, schema_hash, qos, capacity, reader);
                return Result::Ok();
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
                out->clear();
                out->reserve(state_->topics.size());
                for (const auto& entry : state_->topics)
                {
                    out->push_back(entry.second);
                }
                return Result::Ok();
            }

            const std::string& FastddsParticipant::Domain() const { return state_->domain; }

        } // namespace fastrtps
    } // namespace rmw
} // namespace astra
