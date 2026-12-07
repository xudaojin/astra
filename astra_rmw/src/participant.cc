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
#include "astra/rmw/participant.hpp"

namespace astra
{
    namespace rmw
    {

        Participant::~Participant() = default;

        Result Participant::CountEndpoints(const std::string& topic, EndpointCounts* counts) const
        {
            static_cast<void>(topic);
            if (counts != nullptr)
            {
                *counts = EndpointCounts{};
            }
            return Result::Error(ErrorCode::kUnsupported,
                                 "astra_rmw: Participant::CountEndpoints: this backend implements no DDS graph "
                                 "query, so it cannot count endpoints");
        }

        Result Participant::GetParticipants(std::vector<ParticipantInfo>* out) const
        {
            if (out != nullptr)
            {
                out->clear();
            }
            return Result::Error(ErrorCode::kUnsupported,
                                 "astra_rmw: Participant::GetParticipants: this backend implements no DDS graph "
                                 "query, so it cannot list participants");
        }

        Result Participant::GetEndpointInfo(const std::string& topic, std::vector<EndpointInfo>* out) const
        {
            static_cast<void>(topic);
            if (out != nullptr)
            {
                out->clear();
            }
            return Result::Error(ErrorCode::kUnsupported,
                                 "astra_rmw: Participant::GetEndpointInfo: this backend implements no DDS graph "
                                 "query, so it cannot describe endpoints");
        }

    } // namespace rmw
} // namespace astra
