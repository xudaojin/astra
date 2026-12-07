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
#ifndef ASTRA_RMW_CYCLONEDDS_SRC_GRAPH_QUERY_HPP_
#define ASTRA_RMW_CYCLONEDDS_SRC_GRAPH_QUERY_HPP_

#include <chrono>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include <dds/dds.h>

#include "astra/rmw/types.hpp"

namespace astra
{
    namespace rmw
    {
        namespace cyclonedds
        {

            /// How long a snapshot of the DDS graph is reused before it is read again.
            ///
            /// The bound exists for the caller, not for the vendor: a graph query from a
            /// command line tool costs one discovery read, and a burst of queries (a tool
            /// that walks topics, endpoints and participants) must not cost one read each.
            /// 200 ms is short enough that a caller cannot distinguish the cache from the
            /// graph, and long enough to collapse such a burst
            /// (docs/design/astra_rmw_cyclonedds_cpp.md §4.3 (e)).
            inline constexpr std::chrono::milliseconds kGraphCacheTtl(200);

            /// One topic of the graph, in user facing terms.
            struct GraphTopic
            {
                /// User facing topic name, decoded from the DDS name
                /// (docs/02-wire-protocol.md §3).
                std::string name;
                /// Business type name: from the endpoint identity when an endpoint published
                /// one, otherwise the DDS type name the discovery data carries (which on this
                /// wire protocol is the envelope type).
                std::string type_name;
                /// Schema hash from the endpoint identity; empty when nobody published one.
                std::string schema_hash;
                /// Writers and readers of the topic in this domain.
                EndpointCounts counts;
            };

            /// One endpoint of the graph.
            struct GraphEndpoint
            {
                /// The DDS topic name the endpoint carries (needed to look the topic up).
                std::string dds_name;
                /// The DDS type name the discovery data reports (the envelope type).
                std::string dds_type_name;
                /// User facing name of the topic the endpoint carries.
                std::string topic_name;
                /// Guid, kind and business identity of the endpoint.
                EndpointInfo info;
            };

            /// The DDS graph of one participant, read from the builtin topics
            /// DCPSTOPIC/DCPSPUBLICATION/DCPSSUBSCRIPTION/DCPSPARTICIPANT.
            ///
            /// Lifetime: the builtin readers are children of the participant, so this object
            /// must be released before the DDS participant is deleted (ReleaseLocked()).
            ///
            /// Threading: **every** method requires the ParticipantState mutex to be held by
            /// the caller (hence "Locked"), so the module keeps its one-lock rule; the reads
            /// themselves touch only the local builtin reader cache and never block on the
            /// network and never run on a DDS thread
            /// (docs/design/astra_rmw_cyclonedds_cpp.md §3.4).
            class GraphQuery
            {
            public:
                GraphQuery() = default;
                ~GraphQuery();

                GraphQuery(const GraphQuery&) = delete;
                GraphQuery& operator=(const GraphQuery&) = delete;

                /// Refresh the snapshot unless the cached one is younger than kGraphCacheTtl;
                /// create the builtin readers on first use.
                ///
                /// @param participant the DDS participant of the caller.
                ///
                /// Errors: kBackendFailure (a builtin reader could not be created or a read
                /// failed; the message names the builtin topic).
                Result RefreshLocked(dds_entity_t participant);

                /// The topics of the last snapshot, keyed by user facing name and sorted.
                const std::vector<GraphTopic>& TopicsLocked() const { return topics_; }

                /// The endpoints of the last snapshot, in unspecified order.
                const std::vector<GraphEndpoint>& EndpointsLocked() const { return endpoints_; }

                /// The guids of the participants in the last snapshot, including this one.
                const std::vector<std::string>& ParticipantsLocked() const { return participants_; }

                /// Delete the builtin readers. Called while the DDS participant still exists;
                /// afterwards every query recreates them.
                void ReleaseLocked();

            private:
                Result EnsureReadersLocked(dds_entity_t participant);
                /// Read all endpoints of @p reader into @c endpoints_.
                Result ReadEndpointsLocked(dds_entity_t reader, bool is_publisher);
                /// Read the topics and their DDS type names into @p dds_types (DDS name -> type).
                Result ReadTopicsLocked();
                Result ReadParticipantsLocked();
                /// Aggregate @c endpoints_ into @c topics_ (sorted by user facing name).
                void BuildTopicsLocked();

                dds_entity_t topic_reader_{DDS_ENTITY_NIL};
                dds_entity_t publication_reader_{DDS_ENTITY_NIL};
                dds_entity_t subscription_reader_{DDS_ENTITY_NIL};
                dds_entity_t participant_reader_{DDS_ENTITY_NIL};

                std::vector<GraphEndpoint> endpoints_;
                std::vector<std::string> participants_;
                /// DDS topic name -> DDS type name, from DCPSTOPIC.
                std::vector<std::pair<std::string, std::string>> dds_topic_types_;
                std::vector<GraphTopic> topics_;

                bool refreshed_{false};
                std::chrono::steady_clock::time_point refreshed_at_{};
            };

            /// "0110389d.c28e4d6e.adb26789.000001c1": the 16 bytes of @p guid as four groups of
            /// eight lowercase hex digits, big endian within each group.
            std::string FormatGuid(const dds_guid_t& guid);

        } // namespace cyclonedds
    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_CYCLONEDDS_SRC_GRAPH_QUERY_HPP_
