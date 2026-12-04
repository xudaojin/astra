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
#include "astra/rmw_cyclonedds/detail/participant_state.hpp"

#include <string>
#include <utility>

#include "astra/rmw/log_sink.hpp"

namespace astra
{
    namespace rmw
    {
        namespace cyclonedds
        {

            ParticipantState::ParticipantState(std::string domain_name, LogSink sink) :
                domain(std::move(domain_name)), log_sink(sink)
            {
            }

            bool ParticipantState::MarkWarningLocked(const std::string& key) { return warned.insert(key).second; }

            void ParticipantState::Log(int severity, const std::string& message) const
            {
                if (log_sink.log != nullptr)
                {
                    log_sink.log(log_sink.user_data, severity, message.c_str());
                }
            }

        } // namespace cyclonedds
    } // namespace rmw
} // namespace astra
