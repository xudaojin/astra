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
#include "astra/rmw_fastrtps/detail/backend.hpp"

#include <cstdint>
#include <exception>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include <fastdds/dds/core/status/StatusMask.hpp>
#include <fastdds/dds/domain/DomainParticipant.hpp>
#include <fastdds/dds/domain/DomainParticipantFactory.hpp>
#include <fastdds/dds/domain/qos/DomainParticipantQos.hpp>

#include "astra/rmw/backend.hpp"
#include "astra/rmw/log_sink.hpp"
#include "astra/rmw/participant.hpp"
#include "astra/rmw/types.hpp"
#include "astra/rmw_fastrtps/backend.hpp"
#include "astra/rmw_fastrtps/detail/dds_error.hpp"
#include "astra/rmw_fastrtps/detail/participant.hpp"
#include "astra/rmw_fastrtps/detail/participant_state.hpp"

namespace astra
{
    namespace rmw
    {
        namespace fastrtps
        {

            FastddsBackend::FastddsBackend() = default;

            FastddsBackend::~FastddsBackend() { static_cast<void>(Shutdown()); }

            const char* FastddsBackend::Name() const { return kBackendName; }

            Result FastddsBackend::ParseDomain(const std::string& domain, eprosima::fastdds::dds::DomainId_t* out)
            {
                if (domain.empty())
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "Backend::Init",
                                        "the domain must not be empty (\"0\" is the default)");
                }
                long long value = 0;
                try
                {
                    std::size_t consumed = 0;
                    value = std::stoll(domain, &consumed);
                    if (consumed != domain.size())
                    {
                        return LocalFailure(ErrorCode::kInvalidArgument, "Backend::Init",
                                            "the domain '" + domain + "' is not a decimal number");
                    }
                }
                catch (const std::exception&)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "Backend::Init",
                                        "the domain '" + domain + "' is not a decimal number");
                }
                if (value < 0 || value > std::numeric_limits<std::int32_t>::max())
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "Backend::Init",
                                        "the domain '" + domain + "' is outside the DDS domain id range");
                }
                *out = static_cast<eprosima::fastdds::dds::DomainId_t>(value);
                return Result::Ok();
            }

            Result FastddsBackend::Init(const BackendOptions& options)
            {
                eprosima::fastdds::dds::DomainId_t domain_id = 0;
                const Result parsed = ParseDomain(options.domain, &domain_id);
                if (!parsed)
                {
                    return parsed;
                }

                std::lock_guard<std::mutex> lock(mutex_);
                if (initialized_)
                {
                    // Idempotent by contract: a second Init() changes nothing (backend.hpp).
                    return Result::Ok();
                }
                log_sink_ = options.log_sink;
                domain_ = options.domain;
                domain_id_ = domain_id;
                participants_.clear();
                initialized_ = true;
                return Result::Ok();
            }

            Result FastddsBackend::Shutdown()
            {
                std::vector<std::shared_ptr<ParticipantState>> victims;
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    if (!initialized_)
                    {
                        return Result::Ok();
                    }
                    initialized_ = false;
                    victims.reserve(participants_.size());
                    for (const auto& weak : participants_)
                    {
                        if (std::shared_ptr<ParticipantState> state = weak.lock())
                        {
                            victims.push_back(std::move(state));
                        }
                    }
                    participants_.clear();
                }

                // The backend lock is released first: a participant destructor must be able to
                // run concurrently without any lock order question.
                Result first_error = Result::Ok();
                for (const auto& state : victims)
                {
                    std::lock_guard<std::mutex> lock(state->mutex);
                    if (!state->alive)
                    {
                        continue;
                    }
                    state->alive = false;
                    if (state->participant == nullptr)
                    {
                        continue;
                    }
                    const DdsReturnCode deleted =
                        eprosima::fastdds::dds::DomainParticipantFactory::get_instance()->delete_participant(
                            state->participant);
                    state->participant = nullptr;
                    state->publisher = nullptr;
                    state->subscriber = nullptr;
                    state->dds_topics.clear();
                    if (deleted != DdsReturnCode::RETCODE_OK && first_error)
                    {
                        first_error = ReturnCodeFailure(deleted, "delete_participant");
                    }
                }
                return first_error;
            }

            Result FastddsBackend::CreateParticipant(std::unique_ptr<Participant>* out)
            {
                if (out == nullptr)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "Backend::CreateParticipant",
                                        "the participant output is null");
                }
                out->reset();

                std::lock_guard<std::mutex> lock(mutex_);
                if (!initialized_)
                {
                    return LocalFailure(ErrorCode::kNotInitialized, "Backend::CreateParticipant",
                                        "Init() was not called or Shutdown() already ran");
                }
                using eprosima::fastdds::dds::DomainParticipantFactory;
                using eprosima::fastdds::dds::DomainParticipantQos;
                using eprosima::fastdds::dds::StatusMask;
                DomainParticipantQos participant_qos;
                // Discovery of a freshly created peer is what decides whether the first
                // VOLATILE sample survives: until the reader is matched, DDS drops it. The
                // default initial announcement burst (5 announcements, 100 ms apart) leaves a
                // several hundred millisecond blind window when both sides start together, so
                // the burst is tightened (20 announcements, 20 ms apart). The periodic
                // announcement period stays at its default: this only accelerates startup
                // (docs/design §5.7).
                participant_qos.wire_protocol().builtin.discovery_config.initial_announcements.count = 20;
                participant_qos.wire_protocol().builtin.discovery_config.initial_announcements.period =
                    eprosima::fastrtps::Duration_t(0, 20000000U);
                eprosima::fastdds::dds::DomainParticipant* dds_participant =
                    DomainParticipantFactory::get_instance()->create_participant(domain_id_, participant_qos, nullptr,
                                                                                 StatusMask::none());
                if (dds_participant == nullptr)
                {
                    return LocalFailure(ErrorCode::kBackendFailure, "create_participant", "returned null");
                }

                auto state = std::make_shared<ParticipantState>(domain_, log_sink_);
                state->participant = dds_participant;
                std::unique_ptr<Participant> created = std::make_unique<FastddsParticipant>(state);
                participants_.push_back(state);
                *out = std::move(created);
                return Result::Ok();
            }

            bool FastddsBackend::IsInitialized() const
            {
                std::lock_guard<std::mutex> lock(mutex_);
                return initialized_;
            }

        } // namespace fastrtps
    } // namespace rmw
} // namespace astra
