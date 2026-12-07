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
#include "astra/rmw_cyclonedds/detail/backend.hpp"

#include <cstdint>
#include <exception>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include <dds/dds.h>

#include "astra/rmw/backend.hpp"
#include "astra/rmw/log_sink.hpp"
#include "astra/rmw/participant.hpp"
#include "astra/rmw/types.hpp"
#include "astra/rmw_cyclonedds/backend.hpp"
#include "astra/rmw_cyclonedds/detail/dds_error.hpp"
#include "astra/rmw_cyclonedds/detail/participant.hpp"
#include "astra/rmw_cyclonedds/detail/participant_state.hpp"

namespace astra
{
    namespace rmw
    {
        namespace cyclonedds
        {

            CycloneBackend::CycloneBackend() = default;

            CycloneBackend::~CycloneBackend() { static_cast<void>(Shutdown()); }

            const char* CycloneBackend::Name() const { return kBackendName; }

            Result CycloneBackend::ParseDomain(const std::string& domain, dds_domainid_t* out)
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
                *out = static_cast<dds_domainid_t>(value);
                return Result::Ok();
            }

            Result CycloneBackend::Init(const BackendOptions& options)
            {
                dds_domainid_t domain_id = 0;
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

            Result CycloneBackend::Shutdown()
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
                    if (state->graph)
                    {
                        // Builtin readers are children of the participant: release them before it.
                        state->graph->ReleaseLocked();
                    }
                    if (state->participant == DDS_ENTITY_NIL)
                    {
                        continue;
                    }
                    const dds_return_t deleted = dds_delete(state->participant);
                    state->participant = DDS_ENTITY_NIL;
                    state->dds_topics.clear();
                    if (deleted < 0 && first_error)
                    {
                        first_error = DdsFailure(deleted, "dds_delete");
                    }
                }
                return first_error;
            }

            Result CycloneBackend::CreateParticipant(std::unique_ptr<Participant>* out)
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
                const dds_entity_t dds_participant = dds_create_participant(domain_id_, nullptr, nullptr);
                if (dds_participant < 0)
                {
                    return DdsFailure(dds_participant, "dds_create_participant");
                }

                auto state = std::make_shared<ParticipantState>(domain_, log_sink_);
                state->participant = dds_participant;
                std::unique_ptr<Participant> created = std::make_unique<CycloneParticipant>(state);
                participants_.push_back(state);
                *out = std::move(created);
                return Result::Ok();
            }

            bool CycloneBackend::IsInitialized() const
            {
                std::lock_guard<std::mutex> lock(mutex_);
                return initialized_;
            }

        } // namespace cyclonedds
    } // namespace rmw
} // namespace astra
