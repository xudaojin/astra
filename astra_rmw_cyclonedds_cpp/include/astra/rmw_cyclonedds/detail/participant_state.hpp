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
#ifndef ASTRA_RMW_CYCLONEDDS_SRC_PARTICIPANT_STATE_HPP_
#define ASTRA_RMW_CYCLONEDDS_SRC_PARTICIPANT_STATE_HPP_

#include <map>
#include <mutex>
#include <set>
#include <string>

#include <dds/dds.h>

#include "astra/rmw/log_sink.hpp"
#include "astra/rmw/types.hpp"

namespace astra
{
    namespace rmw
    {
        namespace cyclonedds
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
            /// mutex is never held while a thread blocks in dds_waitset_wait() and never
            /// while LogSink::log runs.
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

                /// The DDS participant, DDS_ENTITY_NIL after it was deleted.
                dds_entity_t participant{DDS_ENTITY_NIL};

                /// The domain string exactly as BackendOptions carried it, for Participant::Domain().
                const std::string domain;

                /// The sink installed at Init(); immutable, so it may be read without the lock.
                const LogSink log_sink;

                /// Discovery view: user topic -> business identity (docs/02-wire-protocol.md §7).
                std::map<std::string, TopicNameAndType> topics;

                /// One DDS topic entity per encoded topic name; owned (and deleted) by the
                /// participant, never by an individual writer or reader.
                std::map<std::string, dds_entity_t> dds_topics;

                /// "<topic>|<reason>" keys already reported, so a broken peer cannot flood the
                /// log (docs/02-wire-protocol.md §3).
                std::set<std::string> warned;

                /// True the first time @p key is seen. The caller must hold @c mutex, and must
                /// report only after releasing it.
                bool MarkWarningLocked(const std::string& key);

                /// True when the participant and the backend are still usable; caller holds @c mutex.
                bool IsAliveLocked() const { return alive; }

                /// Emit @p message through the sink. Must be called without holding @c mutex.
                void Log(int severity, const std::string& message) const;
            };

        } // namespace cyclonedds
    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_CYCLONEDDS_SRC_PARTICIPANT_STATE_HPP_
