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
#ifndef ASTRA_RMW_CYCLONEDDS_SRC_SUBSCRIPTION_HPP_
#define ASTRA_RMW_CYCLONEDDS_SRC_SUBSCRIPTION_HPP_

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <string>

#include <dds/dds.h>

#include "astra/rmw/qos.hpp"
#include "astra/rmw/subscription.hpp"
#include "astra/rmw/types.hpp"
#include "astra/rmw_cyclonedds/detail/participant_state.hpp"
#include "astra/rmw_cyclonedds/detail/typed_codec.hpp"
#include "astra/rmw_cyclonedds/detail/watched_entity.hpp"

namespace astra
{
    namespace rmw
    {
        namespace cyclonedds
        {

            /// Cyclone DDS data reader on one topic.
            ///
            /// Two wire paths, chosen once at creation by the type of the topic
            /// (docs/design/astra_rmw_cyclonedds_cpp.md "typed topic"): with a @c codec the
            /// reader carries a real DDS type and every taken sample is converted into the
            /// XCDR1 bytes of the user type; without one it drains the envelope.
            ///
            /// Samples are pulled, never pushed: no listener is installed, so no DDS thread
            /// ever runs code of this module (docs/00 §7). Take() drains the reader into
            /// @c buffered_ so has_more can be answered without a second DDS call, and so a
            /// sample that is dropped for its identity is dropped once, not on every Take.
            class CycloneSubscription final : public Subscription, public WatchedEntity
            {
            public:
                /// Why samples were dropped; the counter half of the "drop + count" contract
                /// (docs/02-wire-protocol.md §3). The LogSink warning is the other half and
                /// fires once per topic and reason.
                struct DropCounts
                {
                    std::uint64_t schema_mismatch{0};
                    std::uint64_t type_name_mismatch{0};
                    std::uint64_t version_mismatch{0};
                    std::uint64_t decode_failed{0};
                };

                CycloneSubscription(std::shared_ptr<ParticipantState> state, std::string topic, std::string type_name,
                                    std::string schema_hash, Qos qos, std::size_t capacity, dds_entity_t reader,
                                    dds_entity_t read_condition, std::unique_ptr<TypedCodec> codec);
                ~CycloneSubscription() override;

                CycloneSubscription(const CycloneSubscription&) = delete;
                CycloneSubscription& operator=(const CycloneSubscription&) = delete;

                Result Take(SerializedMessage* message, bool* taken, bool* has_more) override;
                std::size_t MatchedPublishers() const override;
                const std::string& TopicName() const override { return topic_; }
                const std::string& ExpectedTypeName() const override { return type_name_; }
                const std::string& ExpectedSchemaHash() const override { return schema_hash_; }
                const Qos& GetQos() const override { return qos_; }

                // WatchedEntity, all called with ParticipantState::mutex held.
                dds_entity_t WaitsetTrigger() const override { return read_condition_; }
                bool IsReadyLocked() const override;
                void ForgetWaitSet(CycloneWaitSet* wait_set) override;

                /// Samples dropped for their identity, per reason (diagnostics and tests).
                DropCounts Drops() const;
                /// Dispose/unregister notifications taken off the reader (not deliverable).
                std::uint64_t DisposedSamples() const { return disposed_.load(); }

            private:
                /// Move everything the reader currently holds into @c buffered_, dropping the
                /// samples this subscription must not deliver. The caller holds
                /// ParticipantState::mutex.
                ///
                /// @param[out] error   set when the reader itself failed.
                /// @param[out] warning text to report through the LogSink after unlocking; the
                ///                     first warning of a drain wins, so two drops of the same
                ///                     kind in one call cannot erase each other.
                /// @return false when the reader failed; the buffered samples are still valid.
                bool DrainLocked(Result* error, std::string* warning);

                /// Outcome of one dds_take() of the drain loop.
                enum class TakeStep
                {
                    kEmpty,   ///< the reader has nothing buffered
                    kHandled, ///< one sample was buffered or dropped
                    kFailed,  ///< the reader (or the conversion) failed; @c error says why
                };

                /// One dds_take() on the envelope wire type; caller holds the mutex.
                TakeStep TakeEnvelopeStepLocked(Result* error, std::string* warning);

                /// One dds_take() on the typed topic's C sample; caller holds the mutex.
                TakeStep TakeTypedStepLocked(Result* error, std::string* warning);

                /// Append the once-per-(topic, reason) text to @p warning; caller holds the mutex.
                void ReportDropLocked(const char* reason, const std::string& detail, std::string* warning);

                std::shared_ptr<ParticipantState> state_;
                std::string topic_;
                std::string type_name_;
                std::string schema_hash_;
                Qos qos_;
                std::size_t capacity_;
                dds_entity_t reader_{DDS_ENTITY_NIL};
                dds_entity_t read_condition_{DDS_ENTITY_NIL};
                std::deque<SerializedMessage> buffered_;
                /// Non-null on a typed topic; the envelope path has no DDS type.
                std::unique_ptr<TypedCodec> codec_;
                std::atomic<std::uint64_t> disposed_{0};
                std::atomic<std::uint64_t> dropped_schema_{0};
                std::atomic<std::uint64_t> dropped_type_{0};
                std::atomic<std::uint64_t> dropped_version_{0};
                std::atomic<std::uint64_t> dropped_decode_{0};
            };

        } // namespace cyclonedds
    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_CYCLONEDDS_SRC_SUBSCRIPTION_HPP_