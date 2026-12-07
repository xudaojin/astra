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
#ifndef ASTRA_RMW_FASTRTPS_SRC_PARTICIPANT_STATE_HPP_
#define ASTRA_RMW_FASTRTPS_SRC_PARTICIPANT_STATE_HPP_

#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>

#include <fastdds/dds/domain/DomainParticipant.hpp>
#include <fastdds/dds/publisher/Publisher.hpp>
#include <fastdds/dds/subscriber/Subscriber.hpp>
#include <fastdds/dds/topic/Topic.hpp>

#include "astra/rmw/log_sink.hpp"
#include "astra/rmw/types.hpp"
#include "astra/rmw_fastrtps/detail/graph_cache.hpp"
#include "astra/rmw_fastrtps/detail/schema_topic_data_type.hpp"

namespace astra
{
    namespace rmw
    {
        namespace fastrtps
        {

            /// State shared by one Participant and every entity created from it.
            ///
            /// Why a shared object instead of fields on the Participant: an entity may
            /// outlive its participant (docs/design/astra_rmw.md §5.2 case 2), so "the
            /// participant is gone" has to stay observable after the Participant object was
            /// destroyed. Entities therefore hold a shared_ptr to this state, and the
            /// backend only keeps weak_ptrs (no cycle).
            ///
            /// Threading: every field below is read and written with @c mutex held. The
            /// mutex is never held while a thread blocks in WaitSet::wait() and never while
            /// LogSink::log runs.
            class ParticipantState
            {
            public:
                ParticipantState(std::string domain_name, LogSink sink);

                ParticipantState(const ParticipantState&) = delete;
                ParticipantState& operator=(const ParticipantState&) = delete;

                /// Guards every field below.
                std::mutex mutex;

                /// False once the participant or the backend deleted the DDS participant.
                bool alive{true};

                /// The DDS participant, nullptr after it was deleted.
                eprosima::fastdds::dds::DomainParticipant* participant{nullptr};

                /// The domain string exactly as BackendOptions carried it, for Participant::Domain().
                const std::string domain;

                /// The sink installed at Init(); immutable, so it may be read without the lock.
                const LogSink log_sink;

                /// The discovery view of the domain this participant lives in: the answers of
                /// every graph query (docs/design §3.6, §4.6). Lives as long as the
                /// ParticipantState, which is longer than the DDS participant that reports
                /// into it.
                std::shared_ptr<GraphCache> graph;

                /// One DDS topic entity per encoded topic name; owned (and deleted) by the
                /// participant, never by an individual writer or reader.
                ///
                /// The DDS type travels with it: one topic name carries one type, so creating a
                /// second topic of another type under one name is an error (docs/design
                /// "typed topic", the same rule the Cyclone backend enforces).
                struct DdsTopic
                {
                    eprosima::fastdds::dds::Topic* entity{nullptr};
                    /// DDS type name the topic was created with: the envelope type or an IDL type.
                    std::string type_name;
                };
                std::map<std::string, DdsTopic> dds_topics;

                /// One registered SchemaTopicDataType per DDS type name, in this participant.
                ///
                /// The instance is created once per name and reused by every writer and reader of
                /// that type, because the registration is what names the DDS type of the whole
                /// participant (docs/design "typed topic"). Owned here so the instances live as long
                /// as the DDS participant that registered them.
                std::map<std::string, std::shared_ptr<SchemaTopicDataType>> schema_types;

                /// Lazily created children of the DDS participant; deleted with it.
                eprosima::fastdds::dds::Publisher* publisher{nullptr};
                eprosima::fastdds::dds::Subscriber* subscriber{nullptr};

                /// True once the envelope type was registered on this participant.
                bool type_registered{false};

                /// "<topic>|<reason>" keys already reported, so a broken peer cannot flood the
                /// log (docs/02-wire-protocol.md §3).
                std::set<std::string> warned;

                /// True the first time @p key is seen. The caller must hold @c mutex, and must
                /// report only after releasing it.
                bool MarkWarningLocked(const std::string& key);

                /// True when the participant and the backend are still usable; caller holds @c mutex.
                bool IsAliveLocked() const { return alive; }

                /// Emit @p message through the sink. Must be called without holding @c mutex.
                void Log(int level, const std::string& message) const;
            };

        } // namespace fastrtps
    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_FASTRTPS_SRC_PARTICIPANT_STATE_HPP_
