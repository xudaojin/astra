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
#ifndef ASTRA_RMW_FASTRTPS_SRC_PUBLISHER_HPP_
#define ASTRA_RMW_FASTRTPS_SRC_PUBLISHER_HPP_

#include <cstddef>
#include <memory>
#include <string>

#include <fastdds/dds/publisher/DataWriter.hpp>

#include "astra/rmw/publisher.hpp"
#include "astra/rmw/qos.hpp"
#include "astra/rmw/types.hpp"
#include "astra/rmw_fastrtps/detail/participant_state.hpp"

namespace astra
{
    namespace rmw
    {
        namespace fastrtps
        {

            /// Fast DDS data writer on one topic: the envelope type, or the real IDL type of a typed
            /// topic (docs/design "typed topic").
            class FastddsPublisher final : public Publisher
            {
            public:
                /// @param type_name business type of the topic, compared against every sample's
                ///        @c SerializedMessage::type_name.
                /// @param typed true on a topic whose DDS type is @p type_name itself: the payload is
                ///        then the XCDR1 bytes of the user type and no envelope is built.
                FastddsPublisher(std::shared_ptr<ParticipantState> state, std::string topic, std::string type_name,
                                 bool typed, Qos qos, eprosima::fastdds::dds::DataWriter* writer,
                                 GraphEndpoint endpoint);
                ~FastddsPublisher() override;

                FastddsPublisher(const FastddsPublisher&) = delete;
                FastddsPublisher& operator=(const FastddsPublisher&) = delete;

                Result Publish(const SerializedMessage& message) override;
                std::size_t MatchedSubscriptions() const override;
                const std::string& TopicName() const override { return topic_; }
                const Qos& GetQos() const override { return qos_; }

            private:
                std::shared_ptr<ParticipantState> state_;
                std::string topic_;
                std::string type_name_;
                /// Non-envelope path: the payload is the user type's XCDR1 bytes
                /// (docs/design "typed topic").
                bool typed_{false};
                Qos qos_;
                eprosima::fastdds::dds::DataWriter* writer_{nullptr};
                /// Graph entry of this writer; @c guid_ is what the discovery view is keyed on.
                GraphEndpoint endpoint_;
                std::string guid_;
                /// True once the first Publish() ran its bounded match wait (see publisher.cc).
                bool first_publish_{true};
            };

        } // namespace fastrtps
    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_FASTRTPS_SRC_PUBLISHER_HPP_
