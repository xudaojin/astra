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
#include "astra/rmw_fastrtps/detail/publisher.hpp"

#include <chrono>
#include <cstddef>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>

#include <fastdds/dds/core/status/PublicationMatchedStatus.hpp>
#include <fastdds/dds/publisher/DataWriter.hpp>

#include "astra/rmw/publisher.hpp"
#include "astra/rmw/qos.hpp"
#include "astra/rmw/types.hpp"
#include "astra/rmw_fastrtps/detail/dds_error.hpp"
#include "astra/rmw_fastrtps/detail/participant_state.hpp"
#include "astra/rmw_fastrtps/detail/wire_message.hpp"

namespace astra
{
    namespace rmw
    {
        namespace fastrtps
        {
            namespace
            {

                /// How long the first Publish() of a writer waits for a reader to match.
                ///
                /// A VOLATILE sample written before the peer reader is discovered is silently
                /// dropped by DDS, and Fast DDS reports a match only after its own discovery
                /// exchange. The wait is bounded and happens once per writer, so "publish without
                /// a subscriber does not block" still holds for every later call
                /// (docs/design §3.3.3 #12 and §5.7).
                constexpr std::int64_t kFirstPublishMatchWindowMs = 250;

                /// Grace period after the first match before the first write.
                ///
                /// Fast DDS raises PublicationMatchedStatus before the new reader's history is
                /// able to accept data: a VOLATILE sample written in that window is lost (measured
                /// on Fast DDS 2.14.7, docs/design §8.5). 150 ms is the smallest round value that
                /// was reliable in that measurement; it is paid once per writer.
                constexpr std::int64_t kFirstPublishMatchSettleMs = 150;

            } // namespace

            FastddsPublisher::FastddsPublisher(std::shared_ptr<ParticipantState> state, std::string topic, Qos qos,
                                               eprosima::fastdds::dds::DataWriter* writer) :
                state_(std::move(state)), topic_(std::move(topic)), qos_(qos), writer_(writer)
            {
            }

            FastddsPublisher::~FastddsPublisher()
            {
                std::lock_guard<std::mutex> lock(state_->mutex);
                if (state_->alive && writer_ != nullptr && state_->publisher != nullptr)
                {
                    static_cast<void>(state_->publisher->delete_datawriter(writer_));
                }
                writer_ = nullptr;
            }

            Result FastddsPublisher::Publish(const SerializedMessage& message)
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
                if (writer_ == nullptr)
                {
                    return LocalFailure(ErrorCode::kNotInitialized, "Publisher::Publish", "the data writer is gone");
                }

                if (first_publish_)
                {
                    first_publish_ = false;
                    // The state lock is already held, so the raw matched query is used instead of
                    // MatchedSubscriptions() (which would lock the same mutex again).
                    eprosima::fastdds::dds::PublicationMatchedStatus status{};
                    const auto deadline =
                        std::chrono::steady_clock::now() + std::chrono::milliseconds(kFirstPublishMatchWindowMs);
                    bool matched = false;
                    while (std::chrono::steady_clock::now() < deadline)
                    {
                        status = eprosima::fastdds::dds::PublicationMatchedStatus{};
                        if (writer_->get_publication_matched_status(status) == DdsReturnCode::RETCODE_OK &&
                            status.current_count > 0)
                        {
                            matched = true;
                            break;
                        }
                        std::this_thread::sleep_for(std::chrono::milliseconds(5));
                    }
                    if (matched)
                    {
                        std::this_thread::sleep_for(std::chrono::milliseconds(kFirstPublishMatchSettleMs));
                    }
                }

                if (qos_.liveliness == Liveliness::kManualByTopic)
                {
                    // Manual-by-topic means the writer is the only one asserting its liveliness;
                    // a publish is exactly the moment the lease must be refreshed.
                    static_cast<void>(writer_->assert_liveliness());
                }

                WireMessage wire;
                const Result encoded = EncodeWireMessage(message, &wire);
                if (!encoded)
                {
                    return encoded;
                }
                // write() serializes into a Fast DDS owned payload before it returns: the
                // sample below is dead by the time the next statement runs (docs/design §3.3.3
                // #12; test_lifecycle.cc pins it).
                if (!writer_->write(&wire))
                {
                    return LocalFailure(ErrorCode::kBackendFailure, "write", "the data writer rejected the sample");
                }
                return Result::Ok();
            }

            std::size_t FastddsPublisher::MatchedSubscriptions() const
            {
                std::lock_guard<std::mutex> lock(state_->mutex);
                if (!state_->IsAliveLocked() || writer_ == nullptr)
                {
                    return 0;
                }
                eprosima::fastdds::dds::PublicationMatchedStatus status{};
                if (writer_->get_publication_matched_status(status) != DdsReturnCode::RETCODE_OK)
                {
                    return 0;
                }
                return status.current_count > 0 ? static_cast<std::size_t>(status.current_count) : 0;
            }

        } // namespace fastrtps
    } // namespace rmw
} // namespace astra
