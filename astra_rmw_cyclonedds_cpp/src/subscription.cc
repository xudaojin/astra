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
#include "astra/rmw_cyclonedds/detail/subscription.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <utility>

#include <dds/dds.h>

#include "astra/rmw/qos.hpp"
#include "astra/rmw/subscription.hpp"
#include "astra/rmw/types.hpp"
#include "astra/rmw_cyclonedds/backend.hpp"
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
            namespace
            {

                constexpr int kLogWarning = 2;

            } // namespace

            CycloneSubscription::CycloneSubscription(std::shared_ptr<ParticipantState> state, std::string topic,
                                                     std::string type_name, std::string schema_hash, Qos qos,
                                                     std::size_t capacity, dds_entity_t reader,
                                                     dds_entity_t read_condition,
                                                     std::unique_ptr<TypedCodec> codec) :
                state_(std::move(state)), topic_(std::move(topic)), type_name_(std::move(type_name)),
                schema_hash_(std::move(schema_hash)), qos_(qos), capacity_(capacity), reader_(reader),
                read_condition_(read_condition), codec_(std::move(codec))
            {
            }

            CycloneSubscription::~CycloneSubscription()
            {
                std::lock_guard<std::mutex> lock(state_->mutex);
                static_cast<void>(ForgetAllWaitSets());
                if (state_->alive && reader_ != DDS_ENTITY_NIL)
                {
                    // Deleting the reader also deletes its read condition.
                    static_cast<void>(dds_delete(reader_));
                }
                reader_ = DDS_ENTITY_NIL;
                read_condition_ = DDS_ENTITY_NIL;
            }

            bool CycloneSubscription::DrainLocked(Result* error, std::string* warning)
            {
                std::size_t attempts = 0;
                while (attempts < capacity_ && buffered_.size() < capacity_)
                {
                    ++attempts;
                    const TakeStep step = codec_ == nullptr ? TakeEnvelopeStepLocked(error, warning)
                                                            : TakeTypedStepLocked(error, warning);
                    if (step == TakeStep::kFailed)
                    {
                        return false;
                    }
                    if (step == TakeStep::kEmpty)
                    {
                        return true;
                    }
                }
                return true;
            }

            CycloneSubscription::TakeStep CycloneSubscription::TakeEnvelopeStepLocked(Result* error, std::string* warning)
            {
                // The sample is caller allocated on purpose: dds_take() then fills memory we
                // free with the generated helper, with no middleware loan to return and no
                // lifetime tied to the reader.
                astra_dds_WireMessage* sample = astra_dds_WireMessage__alloc();
                if (sample == nullptr)
                {
                    *error = LocalFailure(ErrorCode::kBackendFailure, "Subscription::Take",
                                          "allocating the receive sample failed");
                    return TakeStep::kFailed;
                }
                std::memset(sample, 0, sizeof(*sample));

                void* buffer[1] = {sample};
                dds_sample_info_t info;
                std::memset(&info, 0, sizeof(info));
                const dds_return_t received = dds_take(read_condition_, buffer, &info, 1, 1);
                if (received < 0)
                {
                    FreeWireMessage(sample);
                    *error = DdsFailure(received, "dds_take");
                    return TakeStep::kFailed;
                }
                if (received == 0)
                {
                    FreeWireMessage(sample);
                    return TakeStep::kEmpty;
                }
                if (!info.valid_data)
                {
                    // A dispose or unregister notification carries no payload to deliver.
                    ++disposed_;
                    FreeWireMessage(sample);
                    return TakeStep::kHandled;
                }

                DecodedWireMessage decoded;
                const Result conversion = DecodeWireMessage(*sample, &decoded);
                if (!conversion)
                {
                    ++dropped_decode_;
                    ReportDropLocked("decode", "a structurally broken sample", warning);
                    FreeWireMessage(sample);
                    return TakeStep::kHandled;
                }
                if (decoded.version_major != kWireVersionMajor)
                {
                    ++dropped_version_;
                    ReportDropLocked("version",
                                     "a sample with wire version " + std::to_string(decoded.version_major) + "." +
                                         std::to_string(decoded.version_minor) + " (this backend speaks " +
                                         std::to_string(kWireVersionMajor) + "." +
                                         std::to_string(kWireVersionMinor) + ")",
                                     warning);
                    FreeWireMessage(sample);
                    return TakeStep::kHandled;
                }
                if (decoded.message.type_name != type_name_)
                {
                    ++dropped_type_;
                    ReportDropLocked("type_name",
                                     "a sample of type '" + decoded.message.type_name + "' (expects '" +
                                         type_name_ + "')",
                                     warning);
                    FreeWireMessage(sample);
                    return TakeStep::kHandled;
                }
                if (decoded.message.schema_hash != schema_hash_)
                {
                    ++dropped_schema_;
                    ReportDropLocked("schema_hash",
                                     "a sample with schema_hash '" + decoded.message.schema_hash + "' (expects '" +
                                         schema_hash_ + "')",
                                     warning);
                    FreeWireMessage(sample);
                    return TakeStep::kHandled;
                }

                buffered_.push_back(std::move(decoded.message));
                FreeWireMessage(sample);
                return TakeStep::kHandled;
            }

            CycloneSubscription::TakeStep CycloneSubscription::TakeTypedStepLocked(Result* error, std::string* warning)
            {
                // A typed topic needs no identity check after the fact: DDS only matches
                // readers and writers of the same type, so every sample the reader delivers is
                // a sample of the type it was created with (docs/design/astra_rmw_cyclonedds_cpp.md
                // "typed topic"). What is left to judge is the conversion.
                void* sample = codec_->AllocateSample();
                if (sample == nullptr)
                {
                    *error = LocalFailure(ErrorCode::kBackendFailure, "Subscription::Take",
                                          "allocating the receive sample of '" + type_name_ + "' failed");
                    return TakeStep::kFailed;
                }

                void* buffer[1] = {sample};
                dds_sample_info_t info;
                std::memset(&info, 0, sizeof(info));
                const dds_return_t received = dds_take(read_condition_, buffer, &info, 1, 1);
                if (received < 0)
                {
                    codec_->FreeSample(sample);
                    *error = DdsFailure(received, "dds_take");
                    return TakeStep::kFailed;
                }
                if (received == 0)
                {
                    codec_->FreeSample(sample);
                    return TakeStep::kEmpty;
                }
                if (!info.valid_data)
                {
                    ++disposed_;
                    codec_->FreeSample(sample);
                    return TakeStep::kHandled;
                }

                SerializedMessage message;
                message.type_name = type_name_;
                std::string detail;
                const bool converted = codec_->WriteSample(sample, &message.payload, &detail);
                codec_->FreeSample(sample);
                if (!converted)
                {
                    ++dropped_decode_;
                    ReportDropLocked("decode", "a sample Cyclone DDS could not serialize: " + detail, warning);
                    return TakeStep::kHandled;
                }

                buffered_.push_back(std::move(message));
                return TakeStep::kHandled;
            }

            void CycloneSubscription::ReportDropLocked(const char* reason, const std::string& detail,
                                                       std::string* warning)
            {
                const std::string key = topic_ + "|" + reason;
                if (!state_->MarkWarningLocked(key))
                {
                    return;
                }
                // Only the first message of a drain is reported: several samples of the same
                // kind can be drained by one Take(), and overwriting here would silence the
                // warning entirely.
                if (!warning->empty())
                {
                    return;
                }
                *warning = ErrorText("subscription on '" + topic_ + "': dropped " + detail +
                                     "; further drops for this reason on this topic stay silent "
                                     "(docs/02-wire-protocol.md §3)");
            }

            Result CycloneSubscription::Take(SerializedMessage* message, bool* taken, bool* has_more)
            {
                if (message == nullptr || taken == nullptr || has_more == nullptr)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "Subscription::Take",
                                        "message, taken and has_more must not be null");
                }
                *taken = false;
                *has_more = false;

                Result error = Result::Ok();
                std::string warning;
                {
                    std::lock_guard<std::mutex> lock(state_->mutex);
                    if (!state_->IsAliveLocked())
                    {
                        return LocalFailure(ErrorCode::kNotInitialized, "Subscription::Take",
                                            "the participant is gone");
                    }
                    const bool reader_ok = DrainLocked(&error, &warning);
                    // On a reader failure the samples drained before it stay buffered: a read
                    // hiccup must not lose data that was already accepted.
                    if (reader_ok && !buffered_.empty())
                    {
                        *message = std::move(buffered_.front());
                        buffered_.pop_front();
                        *taken = true;
                        *has_more = !buffered_.empty();
                    }
                }

                // The sink is called without the lock: a host that logs back into astra cannot
                // deadlock against a concurrent Take or entity destruction.
                if (!warning.empty())
                {
                    state_->Log(kLogWarning, warning);
                }
                return error;
            }

            bool CycloneSubscription::IsReadyLocked() const
            {
                if (!buffered_.empty())
                {
                    return true;
                }
                return dds_triggered(read_condition_) > 0;
            }

            void CycloneSubscription::ForgetWaitSet(CycloneWaitSet* wait_set) { UnregisterWaitSet(wait_set); }

            std::size_t CycloneSubscription::MatchedPublishers() const
            {
                std::lock_guard<std::mutex> lock(state_->mutex);
                if (!state_->IsAliveLocked())
                {
                    return 0;
                }
                dds_subscription_matched_status_t status;
                if (dds_get_subscription_matched_status(reader_, &status) < 0)
                {
                    return 0;
                }
                return static_cast<std::size_t>(status.current_count);
            }

            CycloneSubscription::DropCounts CycloneSubscription::Drops() const
            {
                DropCounts counts;
                counts.schema_mismatch = dropped_schema_.load();
                counts.type_name_mismatch = dropped_type_.load();
                counts.version_mismatch = dropped_version_.load();
                counts.decode_failed = dropped_decode_.load();
                return counts;
            }

        } // namespace cyclonedds
    } // namespace rmw
} // namespace astra