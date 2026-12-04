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
#include "astra/rmw_cyclonedds/detail/publisher.hpp"

#include <cstddef>
#include <memory>
#include <mutex>
#include <string>
#include <utility>

#include <dds/dds.h>

#include "astra/rmw/publisher.hpp"
#include "astra/rmw/qos.hpp"
#include "astra/rmw/types.hpp"
#include "astra/rmw_cyclonedds/detail/dds_error.hpp"
#include "astra/rmw_cyclonedds/detail/participant_state.hpp"
#include "astra/rmw_cyclonedds/detail/wire_codec.hpp"

namespace astra
{
    namespace rmw
    {
        namespace cyclonedds
        {

            CyclonePublisher::CyclonePublisher(std::shared_ptr<ParticipantState> state, std::string topic, Qos qos,
                                               dds_entity_t writer) :
                state_(std::move(state)), topic_(std::move(topic)), qos_(qos), writer_(writer)
            {
            }

            CyclonePublisher::~CyclonePublisher()
            {
                std::lock_guard<std::mutex> lock(state_->mutex);
                if (state_->alive && writer_ != DDS_ENTITY_NIL)
                {
                    static_cast<void>(dds_delete(writer_));
                }
                writer_ = DDS_ENTITY_NIL;
            }

            Result CyclonePublisher::Publish(const SerializedMessage& message)
            {
                // The identity is written into the envelope, so an empty one would produce a
                // sample no subscriber can accept (docs/02-wire-protocol.md §2). A non-empty
                // identity that differs from the publisher's own is deliberately allowed: the
                // mismatch defence belongs to the receiver (contract case d).
                if (message.type_name.empty() || message.schema_hash.empty())
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "Publisher::Publish",
                                        "type_name and schema_hash must not be empty");
                }

                std::lock_guard<std::mutex> lock(state_->mutex);
                if (!state_->IsAliveLocked())
                {
                    return LocalFailure(ErrorCode::kNotInitialized, "Publisher::Publish", "the participant is gone");
                }

                if (qos_.liveliness == Liveliness::kManualByTopic)
                {
                    // Manual-by-topic means the writer is the only one asserting its liveliness;
                    // a publish is exactly the moment the lease must be refreshed.
                    static_cast<void>(dds_assert_liveliness(writer_));
                }

                astra_dds_WireMessage* wire = nullptr;
                const Result encoded = EncodeWireMessage(message, &wire);
                if (!encoded)
                {
                    return encoded;
                }
                const dds_return_t written = dds_write(writer_, wire);
                FreeWireMessage(wire);
                if (written < 0)
                {
                    return DdsFailure(written, "dds_write");
                }
                return Result::Ok();
            }

            std::size_t CyclonePublisher::MatchedSubscriptions() const
            {
                std::lock_guard<std::mutex> lock(state_->mutex);
                if (!state_->IsAliveLocked())
                {
                    return 0;
                }
                dds_publication_matched_status_t status;
                if (dds_get_publication_matched_status(writer_, &status) < 0)
                {
                    return 0;
                }
                return static_cast<std::size_t>(status.current_count);
            }

        } // namespace cyclonedds
    } // namespace rmw
} // namespace astra
