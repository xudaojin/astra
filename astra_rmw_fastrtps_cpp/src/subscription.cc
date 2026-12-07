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
#include "astra/rmw_fastrtps/detail/subscription.hpp"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <utility>

#include <fastdds/dds/core/condition/StatusCondition.hpp>
#include <fastdds/dds/core/status/SubscriptionMatchedStatus.hpp>
#include <fastdds/dds/subscriber/DataReader.hpp>
#include <fastdds/dds/subscriber/SampleInfo.hpp>

#include "astra/rmw/qos.hpp"
#include "astra/rmw/subscription.hpp"
#include "astra/rmw/types.hpp"
#include "astra/rmw_fastrtps/backend.hpp"
#include "astra/rmw_fastrtps/detail/dds_error.hpp"
#include "astra/rmw_fastrtps/detail/participant_state.hpp"
#include "astra/rmw_fastrtps/detail/schema_topic_data_type.hpp"
#include "astra/rmw_fastrtps/detail/wire_message.hpp"

namespace astra
{
    namespace rmw
    {
        namespace fastrtps
        {
            namespace
            {

                constexpr int kLogWarning = 2;

            } // namespace

            FastddsSubscription::FastddsSubscription(std::shared_ptr<ParticipantState> state, std::string topic,
                                                     std::string type_name, std::string schema_hash, bool typed,
                                                     Qos qos, std::size_t capacity,
                                                     eprosima::fastdds::dds::DataReader* reader,
                                                     GraphEndpoint endpoint) :
                state_(std::move(state)), topic_(std::move(topic)), type_name_(std::move(type_name)),
                schema_hash_(std::move(schema_hash)), typed_(typed), qos_(qos), capacity_(capacity), reader_(reader),
                endpoint_(std::move(endpoint)), guid_(endpoint_.guid)
            {
                if (state_->graph != nullptr)
                {
                    state_->graph->AddLocalEndpoint(std::move(endpoint_));
                }
            }

            FastddsSubscription::~FastddsSubscription()
            {
                std::lock_guard<std::mutex> lock(state_->mutex);
                static_cast<void>(ForgetAllWaitSets());
                if (state_->alive && reader_ != nullptr && state_->subscriber != nullptr)
                {
                    static_cast<void>(state_->subscriber->delete_datareader(reader_));
                }
                reader_ = nullptr;
                if (state_->graph != nullptr)
                {
                    state_->graph->RemoveLocalEndpoint(guid_);
                }
            }

            bool FastddsSubscription::DrainLocked(Result* error, std::string* warning)
            {
                std::size_t attempts = 0;
                while (attempts < capacity_ && buffered_.size() < capacity_)
                {
                    if (typed_)
                    {
                        const TakeStep step = TakeTypedStepLocked(error);
                        ++attempts;
                        if (step == TakeStep::kFailed)
                        {
                            return false;
                        }
                        if (step == TakeStep::kEmpty)
                        {
                            return true;
                        }
                        continue;
                    }

                    // Caller allocated sample on purpose: take_next_sample() fills memory we own
                    // and no middleware loan has to be returned.
                    WireMessage wire;
                    eprosima::fastdds::dds::SampleInfo info{};
                    const DdsReturnCode received = reader_->take_next_sample(&wire, &info);
                    ++attempts;
                    if (received == DdsReturnCode::RETCODE_NO_DATA)
                    {
                        return true;
                    }
                    if (received != DdsReturnCode::RETCODE_OK)
                    {
                        *error = ReturnCodeFailure(received, "take_next_sample");
                        return false;
                    }
                    if (!info.valid_data)
                    {
                        // A dispose or unregister notification carries no payload to deliver.
                        ++disposed_;
                        continue;
                    }

                    DecodedWireMessage decoded;
                    const Result conversion = DecodeWireMessage(wire, &decoded);
                    if (!conversion)
                    {
                        ++dropped_decode_;
                        ReportDropLocked("decode", "a structurally broken sample", warning);
                        continue;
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
                        continue;
                    }
                    if (decoded.message.type_name != type_name_)
                    {
                        ++dropped_type_;
                        ReportDropLocked("type_name",
                                         "a sample of type '" + decoded.message.type_name + "' (expects '" +
                                             type_name_ + "')",
                                         warning);
                        continue;
                    }
                    if (decoded.message.schema_hash != schema_hash_)
                    {
                        ++dropped_schema_;
                        ReportDropLocked("schema_hash",
                                         "a sample with schema_hash '" + decoded.message.schema_hash + "' (expects '" +
                                             schema_hash_ + "')",
                                         warning);
                        continue;
                    }

                    buffered_.push_back(std::move(decoded.message));
                }
                return true;
            }

            FastddsSubscription::TakeStep FastddsSubscription::TakeTypedStepLocked(Result* error)
            {
                // A typed topic needs no identity check after the fact: DDS only matches this
                // reader with writers of the type name the topic carries, so every sample the
                // reader delivers is a sample of that type (docs/design "typed topic"). What is
                // left is the copy the data type already made in deserialize().
                TypedSample sample;
                eprosima::fastdds::dds::SampleInfo info{};
                const DdsReturnCode received = reader_->take_next_sample(&sample, &info);
                if (received == DdsReturnCode::RETCODE_NO_DATA)
                {
                    return TakeStep::kEmpty;
                }
                if (received != DdsReturnCode::RETCODE_OK)
                {
                    *error = ReturnCodeFailure(received, "take_next_sample");
                    return TakeStep::kFailed;
                }
                if (!info.valid_data)
                {
                    // A dispose or unregister notification carries no payload to deliver.
                    ++disposed_;
                    return TakeStep::kHandled;
                }

                SerializedMessage message;
                // The DDS type name of a typed topic is the business type name, which is what the
                // interface reports back; a schema hash does not exist for an IDL type.
                message.type_name = type_name_;
                message.payload = std::move(sample.bytes);
                buffered_.push_back(std::move(message));
                return TakeStep::kHandled;
            }

            void FastddsSubscription::ReportDropLocked(const char* reason, const std::string& detail,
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

            Result FastddsSubscription::Take(SerializedMessage* message, bool* taken, bool* has_more)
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
                    if (reader_ == nullptr)
                    {
                        return LocalFailure(ErrorCode::kNotInitialized, "Subscription::Take",
                                            "the data reader is gone");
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

            eprosima::fastdds::dds::Condition& FastddsSubscription::WaitCondition()
            {
                return reader_->get_statuscondition();
            }

            bool FastddsSubscription::IsReadyLocked() const
            {
                if (!buffered_.empty())
                {
                    return true;
                }
                return reader_->get_statuscondition().get_trigger_value();
            }

            void FastddsSubscription::ForgetWaitSet(FastddsWaitSet* wait_set) { UnregisterWaitSet(wait_set); }

            std::size_t FastddsSubscription::MatchedPublishers() const
            {
                std::lock_guard<std::mutex> lock(state_->mutex);
                if (!state_->IsAliveLocked() || reader_ == nullptr)
                {
                    return 0;
                }
                eprosima::fastdds::dds::SubscriptionMatchedStatus status{};
                if (reader_->get_subscription_matched_status(status) != DdsReturnCode::RETCODE_OK)
                {
                    return 0;
                }
                return status.current_count > 0 ? static_cast<std::size_t>(status.current_count) : 0;
            }

            FastddsSubscription::DropCounts FastddsSubscription::Drops() const
            {
                DropCounts counts;
                counts.schema_mismatch = dropped_schema_.load();
                counts.type_name_mismatch = dropped_type_.load();
                counts.version_mismatch = dropped_version_.load();
                counts.decode_failed = dropped_decode_.load();
                return counts;
            }

        } // namespace fastrtps
    } // namespace rmw
} // namespace astra
