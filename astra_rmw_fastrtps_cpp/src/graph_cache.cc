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
 * @date    2026-12-05
 *****************************************************************************/
#include "astra/rmw_fastrtps/detail/graph_cache.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <fastdds/dds/core/policy/QosPolicies.hpp>
#include <fastdds/dds/domain/DomainParticipant.hpp>
#include <fastdds/dds/domain/qos/DomainParticipantQos.hpp>
#include <fastdds/rtps/builtin/data/ParticipantProxyData.h>
#include <fastdds/rtps/builtin/data/ReaderProxyData.h>
#include <fastdds/rtps/builtin/data/WriterProxyData.h>
#include <fastdds/rtps/participant/ParticipantDiscoveryInfo.h>
#include <fastdds/rtps/reader/ReaderDiscoveryInfo.h>
#include <fastdds/rtps/writer/WriterDiscoveryInfo.h>

#include "astra/rmw/types.hpp"
#include "astra/rmw_fastrtps/detail/endpoint_identity.hpp"
#include "astra/rmw_fastrtps/detail/topic_naming.hpp"
#include "astra/rmw_fastrtps/detail/wire_message.hpp"

namespace astra
{
    namespace rmw
    {
        namespace fastrtps
        {
            namespace
            {

                constexpr char kHexDigits[] = "0123456789abcdef";

                /// Append @p count bytes of @p bytes to @p out in groups of four ("aabbccdd.").
                void AppendGroups(const unsigned char* bytes, std::size_t count, std::string* out)
                {
                    for (std::size_t byte = 0; byte < count; ++byte)
                    {
                        if (byte != 0 && byte % 4 == 0)
                        {
                            out->push_back('.');
                        }
                        out->push_back(kHexDigits[(bytes[byte] >> 4) & 0x0F]);
                        out->push_back(kHexDigits[bytes[byte] & 0x0F]);
                    }
                }

            } // namespace

            void RetireGraphCache(std::shared_ptr<GraphCache> cache)
            {
                if (cache == nullptr)
                {
                    return;
                }
                static std::mutex mutex;
                static std::vector<std::shared_ptr<GraphCache>> retired;
                std::lock_guard<std::mutex> lock(mutex);
                retired.push_back(std::move(cache));
            }

            void DetachGraphListener(eprosima::fastdds::dds::DomainParticipant* participant)
            {
                if (participant == nullptr)
                {
                    return;
                }
                // Fast DDS dispatches discovery callbacks from the receiver threads of the domain,
                // and the one that serves every participant of a process may still be running
                // when a participant is deleted. The dispatch is guarded by "the participant has a
                // listener", so clearing it here closes the window that would otherwise let a
                // callback outlive the participant it belongs to (docs/design §8.7).
                //
                // The timeout is bounded on purpose: the delete that follows clears the listener
                // again (DomainParticipantImpl::disable() does it itself), so a callback that is
                // still running must never turn a teardown into an unbounded wait.
                static_cast<void>(participant->set_listener(nullptr, eprosima::fastdds::dds::StatusMask::none(),
                                                            std::chrono::seconds(1)));
            }

            void AnnounceParticipantGone(eprosima::fastdds::dds::DomainParticipant* participant)
            {
                if (participant == nullptr)
                {
                    return;
                }
                eprosima::fastdds::dds::DomainParticipantQos qos;
                if (!participant->get_qos(qos))
                {
                    return;
                }
                const std::string marker(kParticipantGoneIdentity);
                qos.user_data().assign(marker.begin(), marker.end());
                // set_qos() re-announces the participant (SPDP), which is the point: the peers
                // see the goodbye in the same callback a normal participant update arrives in.
                static_cast<void>(participant->set_qos(qos));
            }

            std::string FormatGuid(const eprosima::fastrtps::rtps::GUID_t& guid)
            {
                std::string text;
                text.reserve(35);
                AppendGroups(guid.guidPrefix.value, 12, &text);
                text.push_back('.');
                AppendGroups(guid.entityId.value, 4, &text);
                return text;
            }

            std::string FormatGuidPrefix(const eprosima::fastrtps::rtps::GUID_t& guid)
            {
                std::string text;
                text.reserve(26);
                AppendGroups(guid.guidPrefix.value, 12, &text);
                return text;
            }

            void GraphCache::SetLocalParticipant(const std::string& guid)
            {
                if (guid.empty())
                {
                    return;
                }
                std::lock_guard<std::mutex> lock(mutex_);
                participants_.insert(guid);
            }

            void GraphCache::AddLocalEndpoint(GraphEndpoint endpoint)
            {
                if (endpoint.guid.empty())
                {
                    return;
                }
                std::lock_guard<std::mutex> lock(mutex_);
                if (!endpoint.participant.empty())
                {
                    participants_.insert(endpoint.participant);
                }
                endpoints_[endpoint.guid] = std::move(endpoint);
            }

            void GraphCache::RemoveLocalEndpoint(const std::string& guid)
            {
                std::lock_guard<std::mutex> lock(mutex_);
                endpoints_.erase(guid);
            }

            void GraphCache::ForgetParticipantLocked(const std::string& participant)
            {
                participants_.erase(participant);
                for (auto entry = endpoints_.begin(); entry != endpoints_.end();)
                {
                    entry = entry->second.participant == participant ? endpoints_.erase(entry) : std::next(entry);
                }
            }

            std::vector<TopicNameAndType> GraphCache::Topics() const
            {
                // The topic list of the graph is the topic list of its endpoints: on this single
                // envelope wire protocol a topic exists while at least one endpoint carries it
                // (docs/design/astra_rmw.md §3.11). std::map keeps the answer ordered, so two
                // snapshots of one domain are comparable.
                std::map<std::string, TopicNameAndType> topics;
                std::lock_guard<std::mutex> lock(mutex_);
                for (const auto& entry : endpoints_)
                {
                    const GraphEndpoint& endpoint = entry.second;
                    if (endpoint.topic.empty())
                    {
                        // A peer of another middleware, or one of the builtin topics: not part of
                        // the graph of this wire protocol.
                        continue;
                    }
                    TopicNameAndType& topic = topics[endpoint.topic];
                    if (topic.name.empty())
                    {
                        topic.name = endpoint.topic;
                    }
                    if (topic.type_name.empty())
                    {
                        // A typed endpoint publishes no USER_DATA: its DDS type name IS the business
                        // type name, so the graph reads it from DDS itself (the payoff of D18,
                        // docs/design "typed topic"). An envelope endpoint keeps reporting the
                        // identity it published.
                        if (!endpoint.type_name.empty())
                        {
                            topic.type_name = endpoint.type_name;
                            topic.schema_hash = endpoint.schema_hash;
                        }
                        else if (!endpoint.dds_type_name.empty() && endpoint.dds_type_name != kDdsTypeName)
                        {
                            topic.type_name = endpoint.dds_type_name;
                        }
                    }
                }
                std::vector<TopicNameAndType> out;
                out.reserve(topics.size());
                for (auto& topic : topics)
                {
                    if (topic.second.type_name.empty())
                    {
                        // An endpoint that published no identity still names its DDS type; the
                        // vendor name is the honest answer for it (docs/02-wire-protocol.md §1).
                        topic.second.type_name = kDdsTypeName;
                    }
                    out.push_back(std::move(topic.second));
                }
                return out;
            }

            std::vector<EndpointInfo> GraphCache::Endpoints(const std::string& topic) const
            {
                std::vector<EndpointInfo> out;
                std::lock_guard<std::mutex> lock(mutex_);
                for (const auto& entry : endpoints_)
                {
                    const GraphEndpoint& endpoint = entry.second;
                    if (endpoint.topic != topic)
                    {
                        continue;
                    }
                    EndpointInfo info;
                    info.guid = endpoint.guid;
                    info.is_publisher = endpoint.is_publisher;
                    info.type_name = endpoint.type_name;
                    info.schema_hash = endpoint.schema_hash;
                    if (info.type_name.empty() && endpoint.dds_type_name != kDdsTypeName)
                    {
                        // A typed topic: the DDS type of the endpoint IS the business type, so
                        // there is no endpoint identity in USER_DATA to read and none is needed
                        // (docs/design "typed topic"). An endpoint of the envelope type keeps
                        // reporting an empty name, exactly as before.
                        info.type_name = endpoint.dds_type_name;
                    }
                    out.push_back(std::move(info));
                }
                return out;
            }

            EndpointCounts GraphCache::Count(const std::string& topic) const
            {
                EndpointCounts counts;
                std::lock_guard<std::mutex> lock(mutex_);
                for (const auto& entry : endpoints_)
                {
                    const GraphEndpoint& endpoint = entry.second;
                    if (endpoint.topic != topic)
                    {
                        continue;
                    }
                    if (endpoint.is_publisher)
                    {
                        ++counts.publishers;
                    }
                    else
                    {
                        ++counts.subscribers;
                    }
                }
                return counts;
            }

            std::vector<ParticipantInfo> GraphCache::Participants() const
            {
                std::vector<ParticipantInfo> out;
                std::lock_guard<std::mutex> lock(mutex_);
                out.reserve(participants_.size());
                for (const std::string& guid : participants_)
                {
                    out.push_back(ParticipantInfo{guid});
                }
                return out;
            }

            void GraphCache::on_participant_discovery(
                eprosima::fastdds::dds::DomainParticipant* participant,
                eprosima::fastrtps::rtps::ParticipantDiscoveryInfo&& info)
            {
                static_cast<void>(participant);
                const std::string guid = FormatGuidPrefix(info.info.m_guid);
                if (guid.empty())
                {
                    return;
                }
                // A participant that announced its goodbye (AnnounceParticipantGone()) behaves
                // exactly like one whose dispose arrived: it takes its endpoints with it.
                const std::string marker(kParticipantGoneIdentity);
                const bool said_goodbye = info.info.m_userData.size() == marker.size() &&
                                          std::equal(marker.begin(), marker.end(), info.info.m_userData.begin());

                std::lock_guard<std::mutex> lock(mutex_);
                switch (info.status)
                {
                case eprosima::fastrtps::rtps::ParticipantDiscoveryInfo::REMOVED_PARTICIPANT:
                case eprosima::fastrtps::rtps::ParticipantDiscoveryInfo::DROPPED_PARTICIPANT:
                case eprosima::fastrtps::rtps::ParticipantDiscoveryInfo::IGNORED_PARTICIPANT:
                    ForgetParticipantLocked(guid);
                    break;
                default:
                    if (said_goodbye)
                    {
                        ForgetParticipantLocked(guid);
                        break;
                    }
                    participants_.insert(guid);
                    break;
                }
            }

            void GraphCache::on_publisher_discovery(eprosima::fastdds::dds::DomainParticipant* participant,
                                                    eprosima::fastrtps::rtps::WriterDiscoveryInfo&& info)
            {
                static_cast<void>(participant);
                const std::string guid = FormatGuid(info.info.guid());
                GraphEndpoint endpoint;
                endpoint.guid = guid;
                endpoint.participant = FormatGuidPrefix(info.info.guid());
                endpoint.is_publisher = true;
                const std::string dds_topic = info.info.topicName().to_string();
                static_cast<void>(DecodeTopicName(dds_topic, &endpoint.topic));
                endpoint.dds_type_name = info.info.typeName().to_string();
                static_cast<void>(DecodeEndpointIdentityOf(info.info.m_qos.m_userData, &endpoint.type_name,
                                                           &endpoint.schema_hash));

                std::lock_guard<std::mutex> lock(mutex_);
                switch (info.status)
                {
                case eprosima::fastrtps::rtps::WriterDiscoveryInfo::REMOVED_WRITER:
                case eprosima::fastrtps::rtps::WriterDiscoveryInfo::IGNORED_WRITER:
                    endpoints_.erase(guid);
                    break;
                default:
                    participants_.insert(endpoint.participant);
                    endpoints_[guid] = std::move(endpoint);
                    break;
                }
            }

            void GraphCache::on_subscriber_discovery(eprosima::fastdds::dds::DomainParticipant* participant,
                                                     eprosima::fastrtps::rtps::ReaderDiscoveryInfo&& info)
            {
                static_cast<void>(participant);
                const std::string guid = FormatGuid(info.info.guid());
                GraphEndpoint endpoint;
                endpoint.guid = guid;
                endpoint.participant = FormatGuidPrefix(info.info.guid());
                endpoint.is_publisher = false;
                const std::string dds_topic = info.info.topicName().to_string();
                static_cast<void>(DecodeTopicName(dds_topic, &endpoint.topic));
                endpoint.dds_type_name = info.info.typeName().to_string();
                static_cast<void>(DecodeEndpointIdentityOf(info.info.m_qos.m_userData, &endpoint.type_name,
                                                           &endpoint.schema_hash));

                std::lock_guard<std::mutex> lock(mutex_);
                switch (info.status)
                {
                case eprosima::fastrtps::rtps::ReaderDiscoveryInfo::REMOVED_READER:
                case eprosima::fastrtps::rtps::ReaderDiscoveryInfo::IGNORED_READER:
                    endpoints_.erase(guid);
                    break;
                default:
                    participants_.insert(endpoint.participant);
                    endpoints_[guid] = std::move(endpoint);
                    break;
                }
            }

        } // namespace fastrtps
    } // namespace rmw
} // namespace astra
