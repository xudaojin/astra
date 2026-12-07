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
#include "astra/rmw_cyclonedds/detail/typed_codec.hpp"
#include "astra/rmw_cyclonedds/detail/wire_codec.hpp"

namespace astra
{
    namespace rmw
    {
        namespace cyclonedds
        {

            CyclonePublisher::CyclonePublisher(std::shared_ptr<ParticipantState> state, std::string topic,
                                               std::string type_name, Qos qos, dds_entity_t writer,
                                               std::unique_ptr<TypedCodec> codec) :
                state_(std::move(state)), topic_(std::move(topic)), type_name_(std::move(type_name)), qos_(qos),
                writer_(writer), codec_(std::move(codec))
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
                if (codec_ == nullptr)
                {
                    // The identity is written into the envelope, so an empty one would produce
                    // a sample no subscriber can accept (docs/02-wire-protocol.md §2). A
                    // non-empty identity that differs from the publisher's own is deliberately
                    // allowed: the mismatch defence belongs to the receiver (contract case d).
                    if (message.type_name.empty() || message.schema_hash.empty())
                    {
                        return LocalFailure(ErrorCode::kInvalidArgument, "Publisher::Publish",
                                            "type_name and schema_hash must not be empty");
                    }
                }
                else if (message.type_name != type_name_)
                {
                    // A typed topic carries one DDS type and nothing else names it, so a
                    // sample of another type cannot be expressed on the wire at all: the
                    // substitute identity of the envelope does not exist here. The schema hash
                    // is not compared -- an IDL type has none, type matching is DDS's job.
                    // (docs/design/astra_rmw_cyclonedds_cpp.md "typed topic")
                    return LocalFailure(ErrorCode::kInvalidArgument, "Publisher::Publish",
                                        "the sample names type '" + message.type_name + "' where the topic carries '" +
                                            type_name_ + "'");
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

                if (codec_ != nullptr)
                {
                    // Typed topic: the payload is the XCDR1 encoding of the user type
                    // (astra::typesupport::TypeSupport<T>::Serialize), and the C sample of the
                    // DDS type is built from it. The sample stays valid for the call and is
                    // released right after, so dds_write() never sees memory that is already
                    // gone.
                    void* sample = codec_->AllocateSample();
                    if (sample == nullptr)
                    {
                        return LocalFailure(ErrorCode::kBackendFailure, "Publisher::Publish",
                                            "allocating the DDS sample of '" + type_name_ + "' failed");
                    }
                    std::string detail;
                    if (!codec_->ReadSample(message.payload, sample, &detail))
                    {
                        codec_->FreeSample(sample);
                        return LocalFailure(ErrorCode::kSerializeFailed, "Publisher::Publish",
                                            "the payload is not XCDR1 of '" + type_name_ + "': " + detail);
                    }
                    const dds_return_t written = dds_write(writer_, sample);
                    codec_->FreeSample(sample);
                    if (written < 0)
                    {
                        return DdsFailure(written, "dds_write");
                    }
                    return Result::Ok();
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