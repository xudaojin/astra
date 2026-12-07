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
#ifndef ASTRA_RMW_CYCLONEDDS_SRC_PUBLISHER_HPP_
#define ASTRA_RMW_CYCLONEDDS_SRC_PUBLISHER_HPP_

#include <cstddef>
#include <memory>
#include <string>

#include <dds/dds.h>

#include "astra/rmw/publisher.hpp"
#include "astra/rmw/qos.hpp"
#include "astra/rmw/types.hpp"
#include "astra/rmw_cyclonedds/detail/participant_state.hpp"
#include "astra/rmw_cyclonedds/detail/typed_codec.hpp"

namespace astra
{
    namespace rmw
    {
        namespace cyclonedds
        {

            /// Cyclone DDS data writer on one topic.
            ///
            /// Two wire paths, chosen once at creation by the type of the topic
            /// (docs/design/astra_rmw_cyclonedds_cpp.md "typed topic"): with a @c codec the
            /// writer carries a real DDS type and Publish() converts the XCDR1 bytes of the
            /// user type into that type's C sample; without one it writes the envelope.
            class CyclonePublisher final : public Publisher
            {
            public:
                CyclonePublisher(std::shared_ptr<ParticipantState> state, std::string topic, std::string type_name,
                                 Qos qos, dds_entity_t writer, std::unique_ptr<TypedCodec> codec);
                ~CyclonePublisher() override;

                CyclonePublisher(const CyclonePublisher&) = delete;
                CyclonePublisher& operator=(const CyclonePublisher&) = delete;

                Result Publish(const SerializedMessage& message) override;
                std::size_t MatchedSubscriptions() const override;
                const std::string& TopicName() const override { return topic_; }
                const Qos& GetQos() const override { return qos_; }

            private:
                std::shared_ptr<ParticipantState> state_;
                std::string topic_;
                std::string type_name_;
                Qos qos_;
                dds_entity_t writer_{DDS_ENTITY_NIL};
                /// Non-null on a typed topic; the envelope path has no DDS type.
                std::unique_ptr<TypedCodec> codec_;
            };

        } // namespace cyclonedds
    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_CYCLONEDDS_SRC_PUBLISHER_HPP_