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
#ifndef ASTRA_RMW_FASTRTPS_SRC_BACKEND_HPP_
#define ASTRA_RMW_FASTRTPS_SRC_BACKEND_HPP_

#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "astra/rmw/backend.hpp"
#include "astra/rmw/log_sink.hpp"
#include "astra/rmw/participant.hpp"
#include "astra/rmw/types.hpp"
#include "astra/rmw_fastrtps/detail/graph_cache.hpp"
#include "astra/rmw_fastrtps/detail/participant_state.hpp"

namespace astra
{
    namespace rmw
    {
        namespace fastrtps
        {

            /// The process wide Fast DDS backend of this plugin.
            ///
            /// One period between a successful Init() and the next Shutdown() is one epoch:
            /// Shutdown() marks every participant of that epoch dead and deletes its DDS
            /// participant, so an entity that outlives both stays safe (kNotInitialized)
            /// instead of touching a deleted handle (docs/design/astra_rmw.md §5.2).
            class FastddsBackend final : public Backend
            {
            public:
                FastddsBackend();
                ~FastddsBackend() override;

                FastddsBackend(const FastddsBackend&) = delete;
                FastddsBackend& operator=(const FastddsBackend&) = delete;

                const char* Name() const override;
                Result Init(const BackendOptions& options) override;
                Result Shutdown() override;
                Result CreateParticipant(std::unique_ptr<Participant>* out) override;
                bool IsInitialized() const override;

            private:
                /// Turn Fast DDS's intra-process delivery off for this process.
                ///
                /// The library default (INTRAPROCESS_FULL outside HAVE_STRICT_REALTIME
                /// builds) makes a writer deliver to readers of the same process without
                /// writing the transport, and a match between two participants of one
                /// process then lives in that shortcut instead of in the wire path this
                /// module is built on. See backend.cc for the full reasoning and
                /// docs/design/astra_rmw_fastrtps_cpp.md §8.7.
                static Result PrepareLibrarySettings();

                /// Parse BackendOptions::domain as a decimal DDS domain id.
                ///
                /// DDS domains are created on demand, so "the domain does not exist" is not a
                /// failure mode; what can fail is the value itself (empty, not a number,
                /// negative, above INT32_MAX).
                static Result ParseDomain(const std::string& domain, eprosima::fastdds::dds::DomainId_t* out);

                mutable std::mutex mutex_;
                bool initialized_{false};
                LogSink log_sink_{};
                std::string domain_{"0"};
                eprosima::fastdds::dds::DomainId_t domain_id_{0};
                /// weak_ptr: a participant object may die first, and a dead entity may keep its
                /// state alive after that.
                std::vector<std::weak_ptr<ParticipantState>> participants_;
            };

        } // namespace fastrtps
    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_FASTRTPS_SRC_BACKEND_HPP_
