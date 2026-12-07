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
#include "astra/rmw_cyclonedds/detail/graph_query.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <dds/dds.h>

#include "astra/rmw/types.hpp"
#include "astra/rmw_cyclonedds/detail/dds_error.hpp"
#include "astra/rmw_cyclonedds/detail/endpoint_identity.hpp"
#include "astra/rmw_cyclonedds/detail/topic_naming.hpp"

namespace astra
{
    namespace rmw
    {
        namespace cyclonedds
        {
            namespace
            {

                constexpr std::size_t kReadChunk = 16;
                constexpr char kWhereCreate[] = "dds_create_reader";
                constexpr char kWhereRead[] = "dds_read";

                /// Name of a builtin topic, for error texts a human can act on.
                const char* BuiltinTopicName(bool is_publisher)
                {
                    return is_publisher ? "DCPSPUBLICATION" : "DCPSSUBSCRIPTION";
                }

                /// True when a sample belongs to an instance that is alive right now.
                ///
                /// valid_data alone is not enough: Cyclone 11.0.1 keeps the last valid sample of a
                /// disposed instance in the reader cache next to the dispose sample (same instance
                /// handle, valid_data true, instance_state NOT_ALIVE_DISPOSED), so a filter on
                /// valid_data would report an endpoint that was destroyed long ago. The instance
                /// state of the retained sample is updated to NOT_ALIVE_* (probed with 11.0.1,
                /// docs/design/astra_rmw_cyclonedds_cpp.md §4.3 (e)).
                bool IsAliveInstance(const dds_sample_info_t& info)
                {
                    return info.valid_data && info.instance_state == DDS_ALIVE_INSTANCE_STATE;
                }

                /// Prepare a read buffer of @p count null pointers: a non-null first entry would
                /// make dds_read() reinterpret it as a loan to return instead of filling it.
                void ClearBuffer(void** samples, std::size_t count)
                {
                    for (std::size_t index = 0; index < count; ++index)
                    {
                        samples[index] = nullptr;
                    }
                }

                /// Return the loans of one read batch. A negative return is a vendor error.
                Result ReturnLoans(dds_entity_t reader, void** samples, dds_return_t read)
                {
                    const dds_return_t returned = dds_return_loan(reader, samples, read);
                    if (returned < 0)
                    {
                        return DdsFailure(returned, "dds_return_loan");
                    }
                    return Result::Ok();
                }

            } // namespace

            std::string FormatGuid(const dds_guid_t& guid)
            {
                static const char kHex[] = "0123456789abcdef";
                std::string text;
                text.reserve(35);
                for (std::size_t byte = 0; byte < sizeof(guid.v); ++byte)
                {
                    if (byte != 0 && byte % 4 == 0)
                    {
                        text.push_back('.');
                    }
                    text.push_back(kHex[(guid.v[byte] >> 4) & 0x0F]);
                    text.push_back(kHex[guid.v[byte] & 0x0F]);
                }
                return text;
            }

            GraphQuery::~GraphQuery() { ReleaseLocked(); }

            void GraphQuery::ReleaseLocked()
            {
                const dds_entity_t readers[] = {participant_reader_, subscription_reader_, publication_reader_,
                                                topic_reader_};
                for (const dds_entity_t reader : readers)
                {
                    if (reader != DDS_ENTITY_NIL)
                    {
                        static_cast<void>(dds_delete(reader));
                    }
                }
                participant_reader_ = DDS_ENTITY_NIL;
                subscription_reader_ = DDS_ENTITY_NIL;
                publication_reader_ = DDS_ENTITY_NIL;
                topic_reader_ = DDS_ENTITY_NIL;
                endpoints_.clear();
                topics_.clear();
                participants_.clear();
                dds_topic_types_.clear();
                refreshed_ = false;
            }

            Result GraphQuery::EnsureReadersLocked(dds_entity_t participant)
            {
                if (topic_reader_ != DDS_ENTITY_NIL)
                {
                    return Result::Ok();
                }

                // One reader per builtin topic, top level children of the participant (no
                // subscriber of our own). The default QoS is the only legal one: Cyclone rejects
                // resource limits on a builtin reader.
                const struct
                {
                    dds_entity_t pseudo_topic;
                    const char* name;
                } wanted[] = {
                    {DDS_BUILTIN_TOPIC_DCPSTOPIC, "DCPSTOPIC"},
                    {DDS_BUILTIN_TOPIC_DCPSPUBLICATION, "DCPSPUBLICATION"},
                    {DDS_BUILTIN_TOPIC_DCPSSUBSCRIPTION, "DCPSSUBSCRIPTION"},
                    {DDS_BUILTIN_TOPIC_DCPSPARTICIPANT, "DCPSPARTICIPANT"},
                };

                dds_entity_t created[4] = {DDS_ENTITY_NIL, DDS_ENTITY_NIL, DDS_ENTITY_NIL, DDS_ENTITY_NIL};
                for (std::size_t index = 0; index < 4; ++index)
                {
                    const dds_entity_t reader =
                        dds_create_reader(participant, wanted[index].pseudo_topic, nullptr, nullptr);
                    if (reader < 0)
                    {
                        // Drop what was created so far: a half built graph query must not keep
                        // readers alive until the participant dies.
                        for (const dds_entity_t handle : created)
                        {
                            if (handle != DDS_ENTITY_NIL)
                            {
                                static_cast<void>(dds_delete(handle));
                            }
                        }
                        return LocalFailure(ErrorCode::kBackendFailure, kWhereCreate,
                                            std::string("the builtin reader for ") + wanted[index].name +
                                                " could not be created ("
                                                + DdsErrorName(reader) + ")");
                    }
                    created[index] = reader;
                }

                topic_reader_ = created[0];
                publication_reader_ = created[1];
                subscription_reader_ = created[2];
                participant_reader_ = created[3];
                return Result::Ok();
            }

            Result GraphQuery::ReadEndpointsLocked(dds_entity_t reader, bool is_publisher)
            {
                for (;;)
                {
                    void* samples[kReadChunk];
                    dds_sample_info_t infos[kReadChunk];
                    ClearBuffer(samples, kReadChunk);
                    const dds_return_t read = dds_read(reader, samples, infos, kReadChunk, kReadChunk);
                    if (read < 0)
                    {
                        return LocalFailure(ErrorCode::kBackendFailure, kWhereRead,
                                            std::string("reading ") + BuiltinTopicName(is_publisher) + " failed ("
                                                + DdsErrorName(read) + ")");
                    }
                    const std::size_t count = static_cast<std::size_t>(read);
                    for (std::size_t index = 0; index < count; ++index)
                    {
                        // A destroyed endpoint drops out here: its instance is not alive any more.
                        if (!IsAliveInstance(infos[index]))
                        {
                            continue;
                        }
                        const auto* endpoint = static_cast<const dds_builtintopic_endpoint_t*>(samples[index]);
                        if (endpoint->topic_name == nullptr)
                        {
                            continue;
                        }
                        GraphEndpoint entry;
                        entry.dds_name = endpoint->topic_name;
                        entry.dds_type_name = endpoint->type_name == nullptr ? "" : endpoint->type_name;
                        const Result decoded = DecodeTopicName(entry.dds_name, &entry.topic_name);
                        if (!decoded)
                        {
                            // Not a topic of this wire protocol: a peer of another middleware, or
                            // one of the builtin topics themselves. Neither belongs in the graph of
                            // this protocol.
                            continue;
                        }
                        entry.info.guid = FormatGuid(endpoint->key);
                        entry.info.is_publisher = is_publisher;
                        static_cast<void>(DecodeEndpointIdentityOfQos(endpoint->qos, &entry.info.type_name,
                                                                     &entry.info.schema_hash));
                        endpoints_.push_back(std::move(entry));
                    }
                    const Result returned = ReturnLoans(reader, samples, read);
                    if (!returned)
                    {
                        return returned;
                    }
                    if (count < kReadChunk)
                    {
                        return Result::Ok();
                    }
                }
            }

            Result GraphQuery::ReadTopicsLocked()
            {
                std::set<std::string> seen;
                for (;;)
                {
                    void* samples[kReadChunk];
                    dds_sample_info_t infos[kReadChunk];
                    ClearBuffer(samples, kReadChunk);
                    const dds_return_t read = dds_read(topic_reader_, samples, infos, kReadChunk, kReadChunk);
                    if (read < 0)
                    {
                        return LocalFailure(ErrorCode::kBackendFailure, kWhereRead,
                                            std::string("reading DCPSTOPIC failed (") + DdsErrorName(read) + ")");
                    }
                    const std::size_t count = static_cast<std::size_t>(read);
                    for (std::size_t index = 0; index < count; ++index)
                    {
                        // A disposed topic instance is not a topic of the domain any more.
                        if (!IsAliveInstance(infos[index]))
                        {
                            continue;
                        }
                        const auto* topic = static_cast<const dds_builtintopic_topic_t*>(samples[index]);
                        if (topic->topic_name == nullptr || !seen.insert(topic->topic_name).second)
                        {
                            continue;
                        }
                        dds_topic_types_.emplace_back(topic->topic_name,
                                                      topic->type_name == nullptr ? "" : topic->type_name);
                    }
                    const Result returned = ReturnLoans(topic_reader_, samples, read);
                    if (!returned)
                    {
                        return returned;
                    }
                    if (count < kReadChunk)
                    {
                        return Result::Ok();
                    }
                }
            }

            Result GraphQuery::ReadParticipantsLocked()
            {
                std::set<std::string> seen;
                for (;;)
                {
                    void* samples[kReadChunk];
                    dds_sample_info_t infos[kReadChunk];
                    ClearBuffer(samples, kReadChunk);
                    const dds_return_t read =
                        dds_read(participant_reader_, samples, infos, kReadChunk, kReadChunk);
                    if (read < 0)
                    {
                        return LocalFailure(ErrorCode::kBackendFailure, kWhereRead,
                                            std::string("reading DCPSPARTICIPANT failed (") + DdsErrorName(read)
                                                + ")");
                    }
                    const std::size_t count = static_cast<std::size_t>(read);
                    for (std::size_t index = 0; index < count; ++index)
                    {
                        // A participant that left the domain is not in its view any more.
                        if (!IsAliveInstance(infos[index]))
                        {
                            continue;
                        }
                        const auto* participant = static_cast<const dds_builtintopic_participant_t*>(samples[index]);
                        const std::string guid = FormatGuid(participant->key);
                        if (seen.insert(guid).second)
                        {
                            participants_.push_back(guid);
                        }
                    }
                    const Result returned = ReturnLoans(participant_reader_, samples, read);
                    if (!returned)
                    {
                        return returned;
                    }
                    if (count < kReadChunk)
                    {
                        return Result::Ok();
                    }
                }
            }

            void GraphQuery::BuildTopicsLocked()
            {
                // Membership comes from the endpoints, not from DCPSTOPIC: the topic lifetime is a
                // property of the participants that created it, not of the endpoints a tool cares
                // about, and a topic without an endpoint is not something a subscriber can match
                // any more (docs/design/astra_rmw_cyclonedds_cpp.md §4.3 (e)).
                std::map<std::string, GraphTopic> aggregated;
                for (const GraphEndpoint& endpoint : endpoints_)
                {
                    auto inserted = aggregated.emplace(endpoint.topic_name, GraphTopic{});
                    GraphTopic& topic = inserted.first->second;
                    if (inserted.second)
                    {
                        topic.name = endpoint.topic_name;
                    }
                    if (endpoint.info.is_publisher)
                    {
                        ++topic.counts.publishers;
                    }
                    else
                    {
                        ++topic.counts.subscribers;
                    }
                    if (topic.type_name.empty() && !endpoint.info.type_name.empty())
                    {
                        topic.type_name = endpoint.info.type_name;
                    }
                    if (topic.schema_hash.empty() && !endpoint.info.schema_hash.empty())
                    {
                        topic.schema_hash = endpoint.info.schema_hash;
                    }
                    if (topic.type_name.empty() && !endpoint.dds_type_name.empty())
                    {
                        // No endpoint identity: the graph can still name the DDS type, which on
                        // this wire protocol is the envelope type.
                        topic.type_name = endpoint.dds_type_name;
                    }
                }
                for (const auto& item : dds_topic_types_)
                {
                    std::string user_name;
                    if (!DecodeTopicName(item.first, &user_name))
                    {
                        continue;
                    }
                    const auto found = aggregated.find(user_name);
                    if (found != aggregated.end() && found->second.type_name.empty())
                    {
                        found->second.type_name = item.second;
                    }
                }
                topics_.clear();
                topics_.reserve(aggregated.size());
                for (const auto& item : aggregated)
                {
                    topics_.push_back(item.second);
                }
            }

            Result GraphQuery::RefreshLocked(dds_entity_t participant)
            {
                const auto now = std::chrono::steady_clock::now();
                if (refreshed_ && now - refreshed_at_ < kGraphCacheTtl)
                {
                    return Result::Ok();
                }
                // A failed refresh leaves the snapshot invalid, so the next call retries instead of
                // reporting a stale graph forever.
                refreshed_ = false;

                const Result readers = EnsureReadersLocked(participant);
                if (!readers)
                {
                    return readers;
                }

                endpoints_.clear();
                participants_.clear();
                dds_topic_types_.clear();

                const Result publications = ReadEndpointsLocked(publication_reader_, true);
                if (!publications)
                {
                    return publications;
                }
                const Result subscriptions = ReadEndpointsLocked(subscription_reader_, false);
                if (!subscriptions)
                {
                    return subscriptions;
                }
                const Result topics = ReadTopicsLocked();
                if (!topics)
                {
                    return topics;
                }
                const Result participants = ReadParticipantsLocked();
                if (!participants)
                {
                    return participants;
                }
                BuildTopicsLocked();
                refreshed_at_ = std::chrono::steady_clock::now();
                refreshed_ = true;
                return Result::Ok();
            }

        } // namespace cyclonedds
    } // namespace rmw
} // namespace astra
