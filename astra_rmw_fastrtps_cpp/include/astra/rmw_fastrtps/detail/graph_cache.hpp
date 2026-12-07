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
#ifndef ASTRA_RMW_FASTRTPS_SRC_GRAPH_CACHE_HPP_
#define ASTRA_RMW_FASTRTPS_SRC_GRAPH_CACHE_HPP_

#include <cstddef>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include <fastdds/dds/domain/DomainParticipantListener.hpp>
#include <fastdds/rtps/common/Guid.h>

#include "astra/rmw/types.hpp"

namespace astra
{
    namespace rmw
    {
        namespace fastrtps
        {

            /// One endpoint of the domain graph, as this backend knows it.
            struct GraphEndpoint
            {
                /// 16 byte DDS GUID formatted like the Cyclone backend formats it
                /// ("0110389d.c28e4d6e.adb26789.000001c1"), so two backends name one
                /// endpoint the same way (docs/design §6.3).
                std::string guid;
                /// Formatted GUID prefix of the owning participant: the key the participant
                /// view and the endpoint view are joined on.
                std::string participant;
                /// True for a data writer, false for a data reader.
                bool is_publisher{false};
                /// User facing topic name, empty when the vendor topic name is outside the
                /// "astra__" namespace of this wire protocol.
                std::string topic;
                /// Business identity, decoded from the endpoint USER_DATA; empty for a peer
                /// that published none.
                std::string type_name;
                std::string schema_hash;
                /// DDS type name the endpoint was created with: the envelope type, or the IDL
                /// type of a typed topic -- which is then the business type name as well, because
                /// such an endpoint publishes no USER_DATA (docs/design "typed topic").
                std::string dds_type_name;
            };

            /// The discovery view of one DDS participant: every endpoint of the domain, with
            /// the business identity each one published (docs/design §3.6, §4.6).
            ///
            /// Why a cache and not a per-call read: Fast DDS 2.14 implements neither
            /// DomainParticipant::get_builtin_subscriber() nor get_discovered_topics(), so the
            /// only public way to see the domain is the discovery callbacks of the RTPS
            /// participant listener (DomainParticipantListener::on_publisher_discovery() and
            /// on_subscriber_discovery()). They report an endpoint once, when it appears, and
            /// once when it goes away; the cache is what turns those events into the answers
            /// the graph queries return.
            ///
            /// Own endpoints are reported by the caller, not by the listener: a participant is
            /// not told about its own writers and readers, and the byte identity this backend
            /// writes into their USER_DATA is known before Fast DDS announces it anyway.
            ///
            /// Threading: the callbacks run on Fast DDS discovery threads and the query bodies
            /// on application or tool threads. Every field is read and written under @c mutex_,
            /// which is never held while a DDS call is made.
            class GraphCache final : public eprosima::fastdds::dds::DomainParticipantListener
            {
            public:
                GraphCache() = default;
                ~GraphCache() override = default;

                GraphCache(const GraphCache&) = delete;
                GraphCache& operator=(const GraphCache&) = delete;

                /// Record the participant that owns this cache; it is always part of the
                /// participant view, because a participant is not discovered by itself.
                void SetLocalParticipant(const std::string& guid);

                /// Record one endpoint this backend created.
                void AddLocalEndpoint(GraphEndpoint endpoint);

                /// Forget one endpoint this backend created (its writer/reader is gone).
                void RemoveLocalEndpoint(const std::string& guid);

                /// Every topic of the domain with the business identity its endpoints carry.
                ///
                /// The identity of an endpoint is its USER_DATA; a typed endpoint publishes none, so
                /// its DDS type name is reported instead (docs/design "typed topic").
                std::vector<TopicNameAndType> Topics() const;

                /// Every endpoint of @p topic, @p topic being the canonical user facing name.
                ///
                /// @c EndpointInfo::type_name is backfilled from the DDS type name for a typed
                /// endpoint, and stays empty for an envelope endpoint that published no identity
                /// (docs/design §3.6.3).
                std::vector<EndpointInfo> Endpoints(const std::string& topic) const;

                /// How many writers and readers @p topic has, @p topic being the canonical
                /// user facing name.
                EndpointCounts Count(const std::string& topic) const;

                /// Every participant of the domain, this one included.
                std::vector<ParticipantInfo> Participants() const;

                // DomainParticipantListener: the two callbacks Fast DDS reports discovered
                // endpoints through (docs/design §4.3).
                void on_participant_discovery(eprosima::fastdds::dds::DomainParticipant* participant,
                                              eprosima::fastrtps::rtps::ParticipantDiscoveryInfo&& info) override;
                void on_publisher_discovery(eprosima::fastdds::dds::DomainParticipant* participant,
                                            eprosima::fastrtps::rtps::WriterDiscoveryInfo&& info) override;
                void on_subscriber_discovery(eprosima::fastdds::dds::DomainParticipant* participant,
                                             eprosima::fastrtps::rtps::ReaderDiscoveryInfo&& info) override;

            private:
                /// Drop @p participant and every endpoint it owned; caller holds @c mutex_.
                void ForgetParticipantLocked(const std::string& participant);

                mutable std::mutex mutex_;
                std::set<std::string> participants_;
                std::map<std::string, GraphEndpoint> endpoints_;
            };

            /// The participant USER_DATA of a participant that is about to be torn down.
            ///
            /// Fast DDS 2.14 does not announce a dispose when a participant is deleted: its
            /// teardown shuts the network factory down before the discovery writer would send
            /// one (RTPSParticipantImpl::disable()), so a peer would keep the dead participant
            /// in its view until the 20 s lease expires. A clean shutdown therefore says goodbye
            /// in the standard participant USER_DATA policy, which the peers read in the
            /// CHANGED_QOS_PARTICIPANT callback (docs/design/astra_rmw_fastrtps_cpp.md §3.6.2).
            inline constexpr char kParticipantGoneIdentity[] = "astra:state=gone";

            /// Keep @p cache alive for the rest of the process, without using it any more.
            ///
            /// The discovery listener of a participant is called from the receiver threads of
            /// the domain, and the one that serves several participants of one process may
            /// still dispatch into it while that participant is being deleted. Freeing the
            /// cache at that moment would free a vtable Fast DDS is about to call, so a retired
            /// cache stays allocated. A participant exists once per process-wide context, so
            /// this costs a few hundred bytes per context.
            void RetireGraphCache(std::shared_ptr<GraphCache> cache);

            /// Clear the discovery listener of @p participant, before it is deleted.
            ///
            /// The discovery callbacks run on receiver threads that a domain shares between the
            /// participants of one process, and Fast DDS dispatches them through the participant
            /// listener even while that participant is being torn down. Clearing the listener
            /// first makes the dispatch a guarded no-op instead of a call into a half destroyed
            /// participant (docs/design §8.7).
            void DetachGraphListener(eprosima::fastdds::dds::DomainParticipant* participant);

            /// Tell every peer of @p participant that it is going away, before it is deleted.
            ///
            /// Best effort by contract: a participant that cannot announce its goodbye is still
            /// removed from every peer view when its lease expires.
            void AnnounceParticipantGone(eprosima::fastdds::dds::DomainParticipant* participant);

            /// Format the 16 bytes of @p guid as four groups of four bytes, the identity form
            /// of both Astra backends.
            std::string FormatGuid(const eprosima::fastrtps::rtps::GUID_t& guid);

            /// Format the participant part of @p guid (three groups, 12 bytes).
            std::string FormatGuidPrefix(const eprosima::fastrtps::rtps::GUID_t& guid);

        } // namespace fastrtps
    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_FASTRTPS_SRC_GRAPH_CACHE_HPP_
