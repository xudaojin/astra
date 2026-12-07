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
#include "astra_rmw/testing/backend_contract.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "astra/rmw/guard_condition.hpp"
#include "astra/rmw/log_sink.hpp"
#include "astra/rmw/publisher.hpp"
#include "astra/rmw/qos.hpp"
#include "astra/rmw/subscription.hpp"
#include "astra/rmw/types.hpp"
#include "astra/rmw/wait_set.hpp"

namespace astra
{
    namespace rmw
    {
        namespace testing
        {
            namespace
            {

                constexpr std::int64_t kMillisecondNs = 1000 * 1000;
                /// How long a real backend with asynchronous discovery may take to deliver.
                constexpr std::chrono::milliseconds kDeliveryBudget(3000);
                /// How long a sample that must be dropped is watched for.
                constexpr std::chrono::milliseconds kDropObservationWindow(300);
                /// One wait/poll slice inside a bounded wait loop.
                constexpr std::chrono::milliseconds kPollSlice(20);
                /// How long the graph of a real DDS domain may take to show — or to forget — an
                /// endpoint of another participant. docs/design/astra_rmw.md §3.11 promises the
                /// same bound to callers, so the cases below assert it instead of sleeping.
                constexpr std::chrono::milliseconds kGraphBudget(2000);

                const char* const kTopic = "/vehicle/state";
                const char* const kOtherTopic = "/vehicle/command";
                /// Only the graph cases use this name: they assert that a topic *leaves* the
                /// graph again, which would be flaky on a name another test case (or a stray
                /// process of the same domain) also uses.
                const char* const kGraphTopic = "/contract/graph/probe";
                const char* const kTypeName = "astra.msg.v1.VehicleState";
                const char* const kOtherTypeName = "astra.msg.v1.VehicleCommand";
                const char* const kSchemaHash = "0123456789abcdef0123456789abcdef";
                const char* const kOtherSchemaHash = "fedcba9876543210fedcba9876543210";

                std::int64_t SliceNs() { return static_cast<std::int64_t>(kPollSlice.count()) * kMillisecondNs; }

                /// A sample whose payload deliberately contains a NUL byte and a high bit, so a
                /// backend that treats the payload as a C string loses data visibly.
                SerializedMessage MakeSample(std::int64_t sequence, const std::string& schema_hash = kSchemaHash)
                {
                    SerializedMessage message;
                    message.type_name = kTypeName;
                    message.schema_hash = schema_hash;
                    message.payload = {0x08, 0x96, 0x01, 0x00, 0xFF, 0x7F};
                    message.sequence_number = sequence;
                    message.stamp_sec = 1700000000 + sequence;
                    message.stamp_nanosec = 123456789;
                    return message;
                }

                struct TakeOutcome
                {
                    SerializedMessage message;
                    bool taken{false};
                    bool has_more{false};
                    Result result = Result::Ok();
                };

                TakeOutcome TakeOnce(Subscription& subscription)
                {
                    TakeOutcome outcome;
                    outcome.result = subscription.Take(&outcome.message, &outcome.taken, &outcome.has_more);
                    return outcome;
                }

                /// Take a sample, waiting (through @p wait_set when it is given) until one
                /// arrives or @p budget expires. The deadline, not a fixed sleep, is what makes
                /// this usable against a backend with real discovery.
                TakeOutcome WaitForSample(Subscription& subscription, WaitSet* wait_set,
                                          std::chrono::milliseconds budget)
                {
                    const auto deadline = std::chrono::steady_clock::now() + budget;
                    for (;;)
                    {
                        TakeOutcome outcome = TakeOnce(subscription);
                        if (outcome.taken || !outcome.result)
                        {
                            return outcome;
                        }
                        if (std::chrono::steady_clock::now() >= deadline)
                        {
                            return outcome;
                        }
                        if (wait_set != nullptr)
                        {
                            std::size_t ready = 0;
                            const Result waited = wait_set->Wait(SliceNs(), &ready);
                            if (!waited && waited.code != ErrorCode::kTimeout)
                            {
                                outcome.result = waited;
                                return outcome;
                            }
                        }
                        else
                        {
                            std::this_thread::sleep_for(kPollSlice);
                        }
                    }
                }

                /// A recorded diagnostic, so a case can assert on the sink without printing.
                struct SinkRecorder
                {
                    int last_level{0};
                    std::string last_message;
                    std::size_t count{0};
                };

                /// The guids of @p participants on one line, for a failure message.
                std::string DescribeGuids(const std::vector<ParticipantInfo>& participants)
                {
                    std::string text;
                    for (const ParticipantInfo& participant : participants)
                    {
                        if (!text.empty())
                        {
                            text.append(", ");
                        }
                        text.append(participant.guid);
                    }
                    return text;
                }

                void RecordSink(void* user_data, int level, const char* message)
                {
                    auto* recorder = static_cast<SinkRecorder*>(user_data);
                    if (recorder == nullptr)
                    {
                        return;
                    }
                    ++recorder->count;
                    recorder->last_level = level;
                    recorder->last_message = message == nullptr ? "" : message;
                }

            } // namespace

            void BackendContractTest::SetUp()
            {
                const BackendFactory& factory = GetParam();
                ASSERT_TRUE(static_cast<bool>(factory)) << "the BackendFactory parameter must not be empty";
                backend_ = factory();
                ASSERT_NE(nullptr, backend_) << "the BackendFactory returned a null backend";
            }

            void BackendContractTest::TearDown()
            {
                if (backend_ != nullptr)
                {
                    // Idempotent by contract, so the result is deliberately ignored here.
                    (void)backend_->Shutdown();
                    backend_.reset();
                }
            }

            Backend& BackendContractTest::backend() { return *backend_; }

            std::unique_ptr<Participant> BackendContractTest::NewParticipant()
            {
                std::unique_ptr<Participant> participant;
                const Result result = backend_->CreateParticipant(&participant);
                if (!result)
                {
                    ADD_FAILURE() << "CreateParticipant() failed: " << result.code_name() << ": " << result.message;
                    return nullptr;
                }
                if (participant == nullptr)
                {
                    ADD_FAILURE() << "CreateParticipant() reported success but returned a null participant";
                }
                return participant;
            }

            // (a) Init/Shutdown idempotence and the pre-Init path.
            TEST_P(BackendContractTest, InitAndShutdownAreIdempotent)
            {
                EXPECT_FALSE(backend().IsInitialized()) << "a freshly created backend must not be initialized";

                std::unique_ptr<Participant> before_init;
                const Result premature = backend().CreateParticipant(&before_init);
                EXPECT_FALSE(premature) << "CreateParticipant() must fail before Init()";
                EXPECT_EQ(ErrorCode::kNotInitialized, premature.code) << premature.code_name();
                EXPECT_FALSE(premature.message.empty()) << "a failure must carry a locatable message";
                EXPECT_EQ(nullptr, before_init) << "a failed CreateParticipant() must null the output";

                BackendOptions options;
                options.domain = "42";
                SinkRecorder recorder;
                options.log_sink.log = &RecordSink;
                options.log_sink.user_data = &recorder;

                const Result initialized = backend().Init(options);
                ASSERT_TRUE(initialized) << "Init() failed: " << initialized.code_name() << ": " << initialized.message;
                EXPECT_TRUE(backend().IsInitialized());

                const Result reinitialized = backend().Init(options);
                EXPECT_TRUE(reinitialized)
                    << "Init() must be idempotent: " << reinitialized.code_name() << ": " << reinitialized.message;
                EXPECT_TRUE(backend().IsInitialized());

                std::unique_ptr<Participant> participant = NewParticipant();
                ASSERT_NE(nullptr, participant);
                EXPECT_EQ(std::string("42"), participant->Domain());

                const Result shutdown = backend().Shutdown();
                EXPECT_TRUE(shutdown) << "Shutdown() failed: " << shutdown.code_name() << ": " << shutdown.message;
                EXPECT_FALSE(backend().IsInitialized());

                const Result reshutdown = backend().Shutdown();
                EXPECT_TRUE(reshutdown) << "Shutdown() must be idempotent: " << reshutdown.code_name() << ": "
                                        << reshutdown.message;

                std::unique_ptr<Participant> after_shutdown;
                EXPECT_EQ(ErrorCode::kNotInitialized, backend().CreateParticipant(&after_shutdown).code);
                EXPECT_EQ(nullptr, after_shutdown);

                // 'participant' is destroyed here, after Shutdown(): must be safe.
            }

            // (b) Round trip inside one participant.
            TEST_P(BackendContractTest, PublishSubscribeRoundTripWithinOneParticipant)
            {
                ASSERT_TRUE(backend().Init(BackendOptions{}));
                std::unique_ptr<Participant> participant = NewParticipant();
                ASSERT_NE(nullptr, participant);

                std::unique_ptr<Publisher> publisher;
                std::unique_ptr<Subscription> subscription;
                std::unique_ptr<WaitSet> wait_set;
                ASSERT_TRUE(participant->CreatePublisher(kTopic, kTypeName, kSchemaHash, Qos{}, &publisher));
                ASSERT_TRUE(participant->CreateSubscription(kTopic, kTypeName, kSchemaHash, Qos{}, 8, &subscription));
                ASSERT_TRUE(participant->CreateWaitSet(&wait_set));
                ASSERT_TRUE(wait_set->AddSubscription(subscription.get()));

                const SerializedMessage sent = MakeSample(7);
                const Result published = publisher->Publish(sent);
                ASSERT_TRUE(published) << published.code_name() << ": " << published.message;

                const TakeOutcome outcome = WaitForSample(*subscription, wait_set.get(), kDeliveryBudget);
                ASSERT_TRUE(outcome.taken)
                    << "no sample arrived: " << outcome.result.code_name() << ": " << outcome.result.message;
                EXPECT_FALSE(outcome.has_more);
                EXPECT_EQ(sent.type_name, outcome.message.type_name);
                EXPECT_EQ(sent.schema_hash, outcome.message.schema_hash);
                EXPECT_EQ(sent.payload, outcome.message.payload);
                EXPECT_EQ(sent.sequence_number, outcome.message.sequence_number);
                EXPECT_EQ(sent.stamp_sec, outcome.message.stamp_sec);
                EXPECT_EQ(sent.stamp_nanosec, outcome.message.stamp_nanosec);

                EXPECT_EQ(std::string(kTopic), publisher->TopicName());
                EXPECT_EQ(std::string(kTopic), subscription->TopicName());
                EXPECT_EQ(std::string(kTypeName), subscription->ExpectedTypeName());
                EXPECT_EQ(std::string(kSchemaHash), subscription->ExpectedSchemaHash());
                EXPECT_TRUE(Qos{} == publisher->GetQos()) << "GetQos() must return the requested QoS";

                // Non blocking empty take is a success with taken == false.
                bool taken = true;
                bool has_more = true;
                SerializedMessage empty;
                const Result empty_result = subscription->Take(&empty, &taken, &has_more);
                EXPECT_TRUE(empty_result) << empty_result.code_name() << ": " << empty_result.message;
                EXPECT_FALSE(taken);
                EXPECT_FALSE(has_more);
            }

            // (c) Round trip between two participants of the same backend.
            TEST_P(BackendContractTest, PublishSubscribeRoundTripAcrossParticipants)
            {
                ASSERT_TRUE(backend().Init(BackendOptions{}));
                std::unique_ptr<Participant> publishing_participant = NewParticipant();
                ASSERT_NE(nullptr, publishing_participant);
                std::unique_ptr<Participant> subscribing_participant = NewParticipant();
                ASSERT_NE(nullptr, subscribing_participant);

                std::unique_ptr<Publisher> publisher;
                std::unique_ptr<Subscription> subscription;
                ASSERT_TRUE(publishing_participant->CreatePublisher(kTopic, kTypeName, kSchemaHash, Qos{}, &publisher));
                ASSERT_TRUE(subscribing_participant->CreateSubscription(kTopic, kTypeName, kSchemaHash, Qos{}, 8,
                                                                        &subscription));

                const SerializedMessage sent = MakeSample(11);
                ASSERT_TRUE(publisher->Publish(sent));

                const TakeOutcome outcome = WaitForSample(*subscription, nullptr, kDeliveryBudget);
                ASSERT_TRUE(outcome.taken)
                    << "no sample crossed the participant boundary: " << outcome.result.code_name() << ": "
                    << outcome.result.message;
                EXPECT_EQ(sent.payload, outcome.message.payload);
                EXPECT_EQ(sent.type_name, outcome.message.type_name);
                EXPECT_EQ(sent.schema_hash, outcome.message.schema_hash);
                EXPECT_EQ(sent.sequence_number, outcome.message.sequence_number);

                // Matching is observable once a sample has actually been delivered.
                EXPECT_GT(publisher->MatchedSubscriptions(), std::size_t{0});
                EXPECT_GT(subscription->MatchedPublishers(), std::size_t{0});
            }

            // (d) docs/02-wire-protocol.md §3: a sample with a foreign schema hash is dropped.
            TEST_P(BackendContractTest, MismatchedSchemaHashIsDropped)
            {
                ASSERT_TRUE(backend().Init(BackendOptions{}));
                std::unique_ptr<Participant> participant = NewParticipant();
                ASSERT_NE(nullptr, participant);

                std::unique_ptr<Publisher> publisher;
                std::unique_ptr<Subscription> subscription;
                ASSERT_TRUE(participant->CreatePublisher(kTopic, kTypeName, kSchemaHash, Qos{}, &publisher));
                ASSERT_TRUE(participant->CreateSubscription(kTopic, kTypeName, kSchemaHash, Qos{}, 8, &subscription));

                const SerializedMessage foreign = MakeSample(1, kOtherSchemaHash);
                ASSERT_TRUE(publisher->Publish(foreign));

                const auto deadline = std::chrono::steady_clock::now() + kDropObservationWindow;
                std::size_t observations = 0;
                do
                {
                    const TakeOutcome outcome = TakeOnce(*subscription);
                    ASSERT_TRUE(outcome.result) << outcome.result.code_name() << ": " << outcome.result.message;
                    EXPECT_FALSE(outcome.taken)
                        << "a sample with schema_hash '" << foreign.schema_hash
                        << "' must never reach a subscription expecting '" << kSchemaHash << "'";
                    ++observations;
                    std::this_thread::sleep_for(kPollSlice);
                }
                while (std::chrono::steady_clock::now() < deadline);
                EXPECT_GT(observations, std::size_t{0});

                // The drop is per sample, not a broken subscription: a matching one still arrives.
                const SerializedMessage matching = MakeSample(2, kSchemaHash);
                ASSERT_TRUE(publisher->Publish(matching));
                const TakeOutcome outcome = WaitForSample(*subscription, nullptr, kDeliveryBudget);
                ASSERT_TRUE(outcome.taken)
                    << "the subscription stopped working after a dropped sample: " << outcome.result.code_name() << ": "
                    << outcome.result.message;
                EXPECT_EQ(matching.schema_hash, outcome.message.schema_hash);
                EXPECT_EQ(matching.sequence_number, outcome.message.sequence_number);
            }

            // (e) Every invalid argument is rejected with kInvalidArgument, never
            // silently reinterpreted and never a crash: publisher QoS rules, subscription
            // QoS rules (see the next case), a zero capacity, empty identity fields and null
            // output pointers.
            TEST_P(BackendContractTest, InvalidArgumentsAreRejected)
            {
                ASSERT_TRUE(backend().Init(BackendOptions{}));
                std::unique_ptr<Participant> participant = NewParticipant();
                ASSERT_NE(nullptr, participant);

                Qos zero_depth;
                zero_depth.history = History::kKeepLast;
                zero_depth.depth = 0;

                std::unique_ptr<Publisher> publisher;
                const Result publisher_result =
                    participant->CreatePublisher(kTopic, kTypeName, kSchemaHash, zero_depth, &publisher);
                EXPECT_FALSE(publisher_result);
                EXPECT_EQ(ErrorCode::kInvalidArgument, publisher_result.code) << publisher_result.code_name();
                EXPECT_FALSE(publisher_result.message.empty());
                EXPECT_EQ(nullptr, publisher) << "a rejected CreatePublisher() must null the output";

                Qos negative_deadline;
                negative_deadline.deadline_ns = -1;
                std::unique_ptr<Publisher> deadline_publisher;
                EXPECT_EQ(
                    ErrorCode::kInvalidArgument,
                    participant->CreatePublisher(kTopic, kTypeName, kSchemaHash, negative_deadline, &deadline_publisher)
                        .code);
                EXPECT_EQ(nullptr, deadline_publisher);

                Qos negative_lifespan;
                negative_lifespan.lifespan_ns = -1;
                std::unique_ptr<Publisher> lifespan_publisher;
                EXPECT_EQ(
                    ErrorCode::kInvalidArgument,
                    participant->CreatePublisher(kTopic, kTypeName, kSchemaHash, negative_lifespan, &lifespan_publisher)
                        .code);
                EXPECT_EQ(nullptr, lifespan_publisher);

                Qos negative_lease;
                negative_lease.liveliness = Liveliness::kManualByTopic;
                negative_lease.liveliness_lease_ns = -1;
                std::unique_ptr<Publisher> lease_publisher;
                EXPECT_EQ(ErrorCode::kInvalidArgument,
                          participant->CreatePublisher(kTopic, kTypeName, kSchemaHash, negative_lease, &lease_publisher)
                              .code);
                EXPECT_EQ(nullptr, lease_publisher);

                std::unique_ptr<Subscription> subscription;
                const Result capacity_result =
                    participant->CreateSubscription(kTopic, kTypeName, kSchemaHash, Qos{}, 0, &subscription);
                EXPECT_FALSE(capacity_result);
                EXPECT_EQ(ErrorCode::kInvalidArgument, capacity_result.code) << capacity_result.code_name();
                EXPECT_FALSE(capacity_result.message.empty());
                EXPECT_EQ(nullptr, subscription);

                // Empty identity fields are refused as well.
                std::unique_ptr<Publisher> empty_topic;
                EXPECT_EQ(ErrorCode::kInvalidArgument,
                          participant->CreatePublisher("", kTypeName, kSchemaHash, Qos{}, &empty_topic).code);
                EXPECT_EQ(nullptr, empty_topic);
                std::unique_ptr<Subscription> empty_schema;
                EXPECT_EQ(ErrorCode::kInvalidArgument,
                          participant->CreateSubscription(kTopic, kTypeName, "", Qos{}, 8, &empty_schema).code);
                EXPECT_EQ(nullptr, empty_schema);

                // A null output pointer is a caller bug, not a crash.
                EXPECT_EQ(ErrorCode::kInvalidArgument,
                          participant->CreatePublisher(kTopic, kTypeName, kSchemaHash, Qos{}, nullptr).code);
                EXPECT_EQ(ErrorCode::kInvalidArgument,
                          participant->CreateSubscription(kTopic, kTypeName, kSchemaHash, Qos{}, 8, nullptr).code);
                EXPECT_EQ(ErrorCode::kInvalidArgument, participant->CreateWaitSet(nullptr).code);
                EXPECT_EQ(ErrorCode::kInvalidArgument, participant->CreateGuardCondition(nullptr).code);

                // The participant recovers: valid arguments still work after the rejections.
                ASSERT_TRUE(participant->CreatePublisher(kTopic, kTypeName, kSchemaHash, Qos{}, &publisher));
                ASSERT_TRUE(participant->CreateSubscription(kTopic, kTypeName, kSchemaHash, Qos{}, 8, &subscription));
            }

            // (e) The reader QoS must reach the reader unchanged. DDS matching compares
            // writer and reader QoS (reliability / durability / history / deadline), so a
            // reader that silently fell back to a backend default would never match a
            // reliable writer: no sample, no error. GetQos() is the observable half of that
            // contract, and an invalid QoS must be refused rather than coerced.
            TEST_P(BackendContractTest, SubscriptionQosIsHonoured)
            {
                ASSERT_TRUE(backend().Init(BackendOptions{}));
                std::unique_ptr<Participant> participant = NewParticipant();
                ASSERT_NE(nullptr, participant);

                Qos requested;
                requested.reliability = Reliability::kBestEffort;
                requested.durability = Durability::kTransientLocal;
                requested.history = History::kKeepLast;
                requested.depth = 5;
                requested.deadline_ns = 1000000000;
                requested.lifespan_ns = 2000000000;
                requested.liveliness = Liveliness::kManualByTopic;
                requested.liveliness_lease_ns = 3000000000;

                std::unique_ptr<Publisher> publisher;
                std::unique_ptr<Subscription> subscription;
                ASSERT_TRUE(participant->CreatePublisher(kTopic, kTypeName, kSchemaHash, requested, &publisher));
                const Result created =
                    participant->CreateSubscription(kTopic, kTypeName, kSchemaHash, requested, 8, &subscription);
                ASSERT_TRUE(created) << created.code_name() << ": " << created.message;
                ASSERT_NE(nullptr, subscription.get());

                const Qos& reader_qos = subscription->GetQos();
                EXPECT_EQ(requested.reliability, reader_qos.reliability);
                EXPECT_EQ(requested.durability, reader_qos.durability);
                EXPECT_EQ(requested.history, reader_qos.history);
                EXPECT_EQ(requested.depth, reader_qos.depth);
                EXPECT_EQ(requested.deadline_ns, reader_qos.deadline_ns);
                EXPECT_EQ(requested.lifespan_ns, reader_qos.lifespan_ns);
                EXPECT_EQ(requested.liveliness, reader_qos.liveliness);
                EXPECT_EQ(requested.liveliness_lease_ns, reader_qos.liveliness_lease_ns);
                EXPECT_TRUE(requested == reader_qos) << "Subscription::GetQos() must return the request verbatim";
                EXPECT_TRUE(publisher->GetQos() == requested) << "Publisher::GetQos() must return the request verbatim";

                // A compatible pair with a non-default QoS still delivers.
                ASSERT_TRUE(publisher->Publish(MakeSample(5)));
                const TakeOutcome outcome = WaitForSample(*subscription, nullptr, kDeliveryBudget);
                ASSERT_TRUE(outcome.taken) << outcome.result.code_name() << ": " << outcome.result.message;
                EXPECT_EQ(std::int64_t{5}, outcome.message.sequence_number);

                Qos zero_depth;
                zero_depth.history = History::kKeepLast;
                zero_depth.depth = 0;
                Qos negative_deadline;
                negative_deadline.deadline_ns = -1;
                Qos negative_lifespan;
                negative_lifespan.lifespan_ns = -1;
                Qos negative_lease;
                negative_lease.liveliness = Liveliness::kManualByTopic;
                negative_lease.liveliness_lease_ns = -1;

                std::unique_ptr<Subscription> invalid;
                const Result zero_depth_result =
                    participant->CreateSubscription(kTopic, kTypeName, kSchemaHash, zero_depth, 8, &invalid);
                EXPECT_FALSE(zero_depth_result);
                EXPECT_EQ(ErrorCode::kInvalidArgument, zero_depth_result.code) << zero_depth_result.code_name();
                EXPECT_FALSE(zero_depth_result.message.empty());
                EXPECT_EQ(nullptr, invalid) << "a rejected CreateSubscription() must null the output";

                EXPECT_EQ(
                    ErrorCode::kInvalidArgument,
                    participant->CreateSubscription(kTopic, kTypeName, kSchemaHash, negative_deadline, 8, &invalid)
                        .code);
                EXPECT_EQ(
                    ErrorCode::kInvalidArgument,
                    participant->CreateSubscription(kTopic, kTypeName, kSchemaHash, negative_lifespan, 8, &invalid)
                        .code);
                EXPECT_EQ(
                    ErrorCode::kInvalidArgument,
                    participant->CreateSubscription(kTopic, kTypeName, kSchemaHash, negative_lease, 8, &invalid).code);
                EXPECT_EQ(nullptr, invalid);

                // A zero capacity stays an invalid argument even with a valid QoS.
                EXPECT_EQ(ErrorCode::kInvalidArgument,
                          participant->CreateSubscription(kTopic, kTypeName, kSchemaHash, requested, 0, &invalid).code);
                EXPECT_EQ(nullptr, invalid);
            }


            // (f) Discovery view carries the business identity of a topic.
            //
            // The view is the DDS graph (docs/design/astra_rmw.md §3.11), so it is filled by
            // discovery and not by the Create* call that returned a moment ago: the case waits for
            // its own endpoints to show up, within the same bound every other graph case uses.
            TEST_P(BackendContractTest, TopicNamesAndTypesAreReported)
            {
                ASSERT_TRUE(backend().Init(BackendOptions{}));
                std::unique_ptr<Participant> participant = NewParticipant();
                ASSERT_NE(nullptr, participant);

                std::vector<TopicNameAndType> topics;
                const Result empty_view = participant->GetTopicNamesAndTypes(&topics);
                ASSERT_TRUE(empty_view) << empty_view.code_name() << ": " << empty_view.message;

                std::unique_ptr<Publisher> publisher;
                std::unique_ptr<Subscription> subscription;
                ASSERT_TRUE(participant->CreatePublisher(kTopic, kTypeName, kSchemaHash, Qos{}, &publisher));
                ASSERT_TRUE(participant->CreateSubscription(kOtherTopic, kOtherTypeName, kOtherSchemaHash, Qos{}, 4,
                                                            &subscription));

                const auto find_topic = [&topics](const std::string& name) -> const TopicNameAndType*
                {
                    for (const auto& topic : topics)
                    {
                        if (topic.name == name)
                        {
                            return &topic;
                        }
                    }
                    return nullptr;
                };

                const auto deadline = std::chrono::steady_clock::now() + kGraphBudget;
                for (;;)
                {
                    const Result view = participant->GetTopicNamesAndTypes(&topics);
                    ASSERT_TRUE(view) << view.code_name() << ": " << view.message;
                    if ((find_topic(kTopic) != nullptr && find_topic(kOtherTopic) != nullptr) ||
                        std::chrono::steady_clock::now() >= deadline)
                    {
                        break;
                    }
                    std::this_thread::sleep_for(kPollSlice);
                }

                const TopicNameAndType* state = find_topic(kTopic);
                ASSERT_NE(nullptr, state) << "topic '" << kTopic << "' is missing from GetTopicNamesAndTypes()";
                EXPECT_EQ(std::string(kTypeName), state->type_name);
                EXPECT_EQ(std::string(kSchemaHash), state->schema_hash);

                const TopicNameAndType* command = find_topic(kOtherTopic);
                ASSERT_NE(nullptr, command) << "topic '" << kOtherTopic << "' is missing from GetTopicNamesAndTypes()";
                EXPECT_EQ(std::string(kOtherTypeName), command->type_name);
                EXPECT_EQ(std::string(kOtherSchemaHash), command->schema_hash);

                EXPECT_EQ(ErrorCode::kInvalidArgument, participant->GetTopicNamesAndTypes(nullptr).code);
            }


            // (j) The graph query is domain wide: a topic another participant created is
            // visible, with its endpoint counts, and it is gone again once that participant is
            // destroyed. Every backend of this tree implements the query, so the case does not
            // accept "no graph" as an answer any more (docs/design/astra_rmw.md §7.2).
            TEST_P(BackendContractTest, GraphQueryFollowsAnotherParticipant)
            {
                ASSERT_TRUE(backend().Init(BackendOptions{}));
                std::unique_ptr<Participant> owner = NewParticipant();
                ASSERT_NE(nullptr, owner);
                std::unique_ptr<Participant> observer = NewParticipant();
                ASSERT_NE(nullptr, observer);

                std::unique_ptr<Publisher> publisher;
                std::unique_ptr<Subscription> subscription;
                ASSERT_TRUE(owner->CreatePublisher(kGraphTopic, kTypeName, kSchemaHash, Qos{}, &publisher));
                ASSERT_TRUE(owner->CreateSubscription(kGraphTopic, kTypeName, kSchemaHash, Qos{}, 4, &subscription));

                EndpointCounts counts;
                const Result counted = observer->CountEndpoints(kGraphTopic, &counts);
                ASSERT_TRUE(counted) << counted.code_name() << ": " << counted.message;

                // Discovery is asynchronous on a real DDS domain: poll to a deadline, never sleep
                // a fixed amount.
                const auto published_deadline = std::chrono::steady_clock::now() + kGraphBudget;
                for (;;)
                {
                    ASSERT_TRUE(observer->CountEndpoints(kGraphTopic, &counts))
                        << "CountEndpoints() failed while polling";
                    if (counts.publishers >= 1 && counts.subscribers >= 1)
                    {
                        break;
                    }
                    ASSERT_LT(std::chrono::steady_clock::now(), published_deadline)
                        << "the graph did not show the endpoints of another participant within 2 s; last counts: "
                        << counts.publishers << " publishers, " << counts.subscribers << " subscribers";
                    std::this_thread::sleep_for(kPollSlice);
                }

                // The topic itself is in the graph, with a type name the observer can read.
                bool visible = false;
                std::string observed_type;
                const auto visible_deadline = std::chrono::steady_clock::now() + kGraphBudget;
                for (;;)
                {
                    std::vector<TopicNameAndType> topics;
                    ASSERT_TRUE(observer->GetTopicNamesAndTypes(&topics)) << "GetTopicNamesAndTypes() must succeed";
                    for (const TopicNameAndType& topic : topics)
                    {
                        if (topic.name == kGraphTopic)
                        {
                            visible = true;
                            observed_type = topic.type_name;
                        }
                    }
                    if (visible || std::chrono::steady_clock::now() >= visible_deadline)
                    {
                        break;
                    }
                    std::this_thread::sleep_for(kPollSlice);
                }
                ASSERT_TRUE(visible) << "topic '" << kGraphTopic
                                     << "' of another participant is missing from the graph of this one";
                EXPECT_FALSE(observed_type.empty()) << "a graph entry must carry a type name";

                // Both participants are in the domain view, the observer itself included. Other
                // processes may share the domain (this case only owns kGraphTopic), so the case does
                // not assume the view holds exactly two entries: it asserts below that the destroyed
                // participant's guid is gone from the set that held it.
                std::vector<ParticipantInfo> participants;
                ASSERT_TRUE(observer->GetParticipants(&participants))
                    << "GetParticipants() must succeed on a backend that answered CountEndpoints()";
                ASSERT_GE(participants.size(), std::size_t{2})
                    << "the domain view must hold at least the owner and the observer of this case";
                for (const ParticipantInfo& participant : participants)
                {
                    EXPECT_FALSE(participant.guid.empty()) << "a participant guid must not be empty";
                }

                // Destroying the owner takes its endpoints — and therefore its topic and its
                // participant — out of the graph within the same bound.
                publisher.reset();
                subscription.reset();
                owner.reset();

                const auto forgotten_deadline = std::chrono::steady_clock::now() + kGraphBudget;
                for (;;)
                {
                    EndpointCounts after{};
                    ASSERT_TRUE(observer->CountEndpoints(kGraphTopic, &after)) << "CountEndpoints() failed after teardown";
                    std::vector<TopicNameAndType> topics;
                    ASSERT_TRUE(observer->GetTopicNamesAndTypes(&topics));
                    const bool still_there = [](const std::vector<TopicNameAndType>& list)
                    {
                        for (const TopicNameAndType& topic : list)
                        {
                            if (topic.name == kGraphTopic)
                            {
                                return true;
                            }
                        }
                        return false;
                    }(topics);
                    std::vector<ParticipantInfo> remaining;
                    ASSERT_TRUE(observer->GetParticipants(&remaining));
                    // A guid that was there before the destruction and is not there now: with a
                    // domain that others may share, "one participant left" would be a wrong
                    // assertion, "one participant of this case left" is the property.
                    const bool participant_gone =
                        std::any_of(participants.begin(), participants.end(),
                                    [&remaining](const ParticipantInfo& before)
                                    {
                                        return std::none_of(remaining.begin(), remaining.end(),
                                                            [&before](const ParticipantInfo& after)
                                                            { return after.guid == before.guid; });
                                    });
                    if (after.publishers == 0 && after.subscribers == 0 && !still_there && participant_gone)
                    {
                        break;
                    }
                    ASSERT_LT(std::chrono::steady_clock::now(), forgotten_deadline)
                        << "the graph still reports the destroyed endpoints (counts: " << after.publishers << "/"
                        << after.subscribers << ", topic listed: " << still_there << ", participants left: "
                        << remaining.size() << " [" << DescribeGuids(remaining) << "], before: ["
                        << DescribeGuids(participants) << "]) after 2 s";
                    std::this_thread::sleep_for(kPollSlice);
                }

                // Null and empty inputs stay invalid arguments on the graph queries as well.
                EXPECT_EQ(ErrorCode::kInvalidArgument, observer->CountEndpoints(kGraphTopic, nullptr).code);
                EXPECT_EQ(ErrorCode::kInvalidArgument, observer->CountEndpoints(std::string(), &counts).code);
                EXPECT_EQ(ErrorCode::kInvalidArgument, observer->GetParticipants(nullptr).code);
            }

            // (k) Endpoint identity: the graph tells which business type an endpoint carries, on a
            // wire protocol whose DDS type is the same envelope type for every topic. That is only
            // possible if the endpoint published its identity next to its samples
            // (docs/design/astra_rmw.md §3.11, docs/design/astra_rmw_cyclonedds_cpp.md §3.5).
            TEST_P(BackendContractTest, EndpointInfoCarriesTheBusinessIdentity)
            {
                ASSERT_TRUE(backend().Init(BackendOptions{}));
                std::unique_ptr<Participant> owner = NewParticipant();
                ASSERT_NE(nullptr, owner);
                std::unique_ptr<Participant> observer = NewParticipant();
                ASSERT_NE(nullptr, observer);

                std::unique_ptr<Publisher> publisher;
                std::unique_ptr<Subscription> subscription;
                ASSERT_TRUE(owner->CreatePublisher(kGraphTopic, kTypeName, kSchemaHash, Qos{}, &publisher));
                ASSERT_TRUE(owner->CreateSubscription(kGraphTopic, kTypeName, kSchemaHash, Qos{}, 4, &subscription));

                std::vector<EndpointInfo> endpoints;
                const Result queried = observer->GetEndpointInfo(kGraphTopic, &endpoints);
                ASSERT_TRUE(queried) << queried.code_name() << ": " << queried.message;

                const auto is_writer = [](const EndpointInfo& endpoint) { return endpoint.is_publisher; };
                const auto is_reader = [](const EndpointInfo& endpoint) { return !endpoint.is_publisher; };
                const auto deadline = std::chrono::steady_clock::now() + kGraphBudget;
                for (;;)
                {
                    ASSERT_TRUE(observer->GetEndpointInfo(kGraphTopic, &endpoints))
                        << "GetEndpointInfo() failed while polling";
                    const bool have_writer = std::any_of(endpoints.begin(), endpoints.end(), is_writer);
                    const bool have_reader = std::any_of(endpoints.begin(), endpoints.end(), is_reader);
                    if (have_writer && have_reader)
                    {
                        break;
                    }
                    ASSERT_LT(std::chrono::steady_clock::now(), deadline)
                        << "the endpoints of another participant did not appear within 2 s (" << endpoints.size()
                        << " entries)";
                    std::this_thread::sleep_for(kPollSlice);
                }

                for (const EndpointInfo& endpoint : endpoints)
                {
                    EXPECT_FALSE(endpoint.guid.empty()) << "an endpoint must carry a guid";
                    EXPECT_EQ(std::string(kTypeName), endpoint.type_name)
                        << "an endpoint of '" << kGraphTopic << "' must report the business type it publishes";
                    EXPECT_EQ(std::string(kSchemaHash), endpoint.schema_hash)
                        << "an endpoint of '" << kGraphTopic << "' must report the schema hash it publishes";
                }

                // A topic nobody created is an empty answer, not an error, and the arguments are
                // validated like everywhere else.
                std::vector<EndpointInfo> none;
                none.push_back(EndpointInfo{"stale", true, "stale", "stale"});
                ASSERT_TRUE(observer->GetEndpointInfo(kOtherTopic, &none))
                    << "a topic with no endpoint must be an empty answer";
                EXPECT_TRUE(none.empty()) << "the output must be cleared before it is filled";
                EXPECT_EQ(ErrorCode::kInvalidArgument, observer->GetEndpointInfo(std::string(), &none).code);
                EXPECT_EQ(ErrorCode::kInvalidArgument, observer->GetEndpointInfo(kGraphTopic, nullptr).code);
            }

            // (g) Timeout semantics of WaitSet.
            TEST_P(BackendContractTest, WaitSetTimesOutWhenNothingIsReady)
            {
                ASSERT_TRUE(backend().Init(BackendOptions{}));
                std::unique_ptr<Participant> participant = NewParticipant();
                ASSERT_NE(nullptr, participant);

                std::unique_ptr<Subscription> subscription;
                std::unique_ptr<WaitSet> wait_set;
                ASSERT_TRUE(participant->CreateSubscription(kTopic, kTypeName, kSchemaHash, Qos{}, 8, &subscription));
                ASSERT_TRUE(participant->CreateWaitSet(&wait_set));
                ASSERT_TRUE(wait_set->AddSubscription(subscription.get()));

                constexpr std::int64_t kTimeoutNs = 50 * kMillisecondNs;
                std::size_t ready = 1234;
                const auto start = std::chrono::steady_clock::now();
                const Result timed_out = wait_set->Wait(kTimeoutNs, &ready);
                const auto elapsed =
                    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start)
                        .count();
                EXPECT_EQ(ErrorCode::kTimeout, timed_out.code) << timed_out.code_name();
                EXPECT_FALSE(timed_out);
                EXPECT_EQ(std::size_t{0}, ready);
                EXPECT_GE(elapsed, 45) << "Wait() returned before its timeout";
                EXPECT_LT(elapsed, 5000) << "Wait() overshot its timeout";

                ready = 1234;
                EXPECT_EQ(ErrorCode::kTimeout, wait_set->Wait(0, &ready).code) << "timeout 0 must poll, not block";
                EXPECT_EQ(std::size_t{0}, ready);

                EXPECT_EQ(ErrorCode::kInvalidArgument, wait_set->Wait(0, nullptr).code);

                // A negative timeout means "forever": the only way out is another thread.
                Result wake_result = Result::Error(ErrorCode::kBackendFailure, "Wake() was never called");
                std::thread waker(
                    [&wait_set, &wake_result]()
                    {
                        std::this_thread::sleep_for(std::chrono::milliseconds(50));
                        wake_result = wait_set->Wake();
                    });
                ready = 1234;
                const Result woken = wait_set->Wait(-1, &ready);
                waker.join();
                EXPECT_EQ(ErrorCode::kOk, woken.code) << woken.code_name() << ": " << woken.message;
                EXPECT_TRUE(wake_result) << wake_result.code_name() << ": " << wake_result.message;
                EXPECT_EQ(std::size_t{0}, ready) << "a Wake() reports no ready entity";
            }

            // (g) Wake-up paths: buffered data and guard conditions.
            TEST_P(BackendContractTest, WaitSetReturnsForDataAndGuardCondition)
            {
                ASSERT_TRUE(backend().Init(BackendOptions{}));
                std::unique_ptr<Participant> participant = NewParticipant();
                ASSERT_NE(nullptr, participant);

                std::unique_ptr<WaitSet> wait_set;
                std::unique_ptr<GuardCondition> guard_condition;
                ASSERT_TRUE(participant->CreateWaitSet(&wait_set));
                ASSERT_TRUE(participant->CreateGuardCondition(&guard_condition));
                ASSERT_TRUE(wait_set->AddGuardCondition(guard_condition.get()));

                // A trigger is an edge and survives until it is consumed.
                ASSERT_TRUE(guard_condition->Trigger());
                std::size_t ready = 0;
                const Result triggered = wait_set->Wait(SliceNs(), &ready);
                EXPECT_EQ(ErrorCode::kOk, triggered.code) << triggered.code_name() << ": " << triggered.message;
                EXPECT_GE(ready, std::size_t{1});
                EXPECT_TRUE(guard_condition->TakeTrigger());
                EXPECT_FALSE(guard_condition->TakeTrigger()) << "a trigger must be consumed exactly once";

                ready = 1234;
                EXPECT_EQ(ErrorCode::kTimeout, wait_set->Wait(SliceNs(), &ready).code);
                EXPECT_EQ(std::size_t{0}, ready);

                // Trigger from another thread wakes an infinite wait.
                Result trigger_result = Result::Error(ErrorCode::kBackendFailure, "Trigger() was never called");
                std::thread trigger_thread(
                    [&guard_condition, &trigger_result]()
                    {
                        std::this_thread::sleep_for(std::chrono::milliseconds(50));
                        trigger_result = guard_condition->Trigger();
                    });
                ready = 0;
                const Result blocked = wait_set->Wait(-1, &ready);
                trigger_thread.join();
                EXPECT_EQ(ErrorCode::kOk, blocked.code) << blocked.code_name() << ": " << blocked.message;
                EXPECT_TRUE(trigger_result) << trigger_result.code_name() << ": " << trigger_result.message;
                EXPECT_GE(ready, std::size_t{1});
                EXPECT_TRUE(guard_condition->TakeTrigger());

                // Buffered data wakes the wait set as well.
                std::unique_ptr<Publisher> publisher;
                std::unique_ptr<Subscription> subscription;
                ASSERT_TRUE(participant->CreatePublisher(kTopic, kTypeName, kSchemaHash, Qos{}, &publisher));
                ASSERT_TRUE(participant->CreateSubscription(kTopic, kTypeName, kSchemaHash, Qos{}, 8, &subscription));
                ASSERT_TRUE(wait_set->AddSubscription(subscription.get()));
                ASSERT_TRUE(publisher->Publish(MakeSample(3)));
                const TakeOutcome outcome = WaitForSample(*subscription, wait_set.get(), kDeliveryBudget);
                ASSERT_TRUE(outcome.taken) << outcome.result.code_name() << ": " << outcome.result.message;
                EXPECT_EQ(std::int64_t{3}, outcome.message.sequence_number);

                // Registration validation.
                EXPECT_EQ(ErrorCode::kAlreadyExists, wait_set->AddSubscription(subscription.get()).code);
                EXPECT_EQ(ErrorCode::kAlreadyExists, wait_set->AddGuardCondition(guard_condition.get()).code);
                EXPECT_EQ(ErrorCode::kInvalidArgument, wait_set->AddSubscription(nullptr).code);
                EXPECT_EQ(ErrorCode::kInvalidArgument, wait_set->AddGuardCondition(nullptr).code);
            }

            // (h) Destruction order: entities may outlive their participant, Shutdown is safe
            // afterwards and nothing crashes on a stale object.
            TEST_P(BackendContractTest, DestructionOrderAndStaleEntitiesAreSafe)
            {
                ASSERT_TRUE(backend().Init(BackendOptions{}));
                std::unique_ptr<Participant> participant = NewParticipant();
                ASSERT_NE(nullptr, participant);

                std::unique_ptr<Publisher> publisher;
                std::unique_ptr<Subscription> subscription;
                std::unique_ptr<WaitSet> wait_set;
                std::unique_ptr<GuardCondition> guard_condition;
                ASSERT_TRUE(participant->CreatePublisher(kTopic, kTypeName, kSchemaHash, Qos{}, &publisher));
                ASSERT_TRUE(participant->CreateSubscription(kTopic, kTypeName, kSchemaHash, Qos{}, 8, &subscription));
                ASSERT_TRUE(participant->CreateWaitSet(&wait_set));
                ASSERT_TRUE(participant->CreateGuardCondition(&guard_condition));
                ASSERT_TRUE(wait_set->AddSubscription(subscription.get()));
                ASSERT_TRUE(wait_set->AddGuardCondition(guard_condition.get()));

                const std::string topic_name = publisher->TopicName();
                const Qos qos = publisher->GetQos();

                participant.reset();

                std::size_t ready = 1234;
                const Result waited = wait_set->Wait(SliceNs(), &ready);
                EXPECT_FALSE(waited) << "Wait() must fail, not crash, after the participant was destroyed";
                EXPECT_EQ(ErrorCode::kNotInitialized, waited.code) << waited.code_name() << ": " << waited.message;

                const Result published = publisher->Publish(MakeSample(4));
                EXPECT_EQ(ErrorCode::kNotInitialized, published.code)
                    << published.code_name() << ": " << published.message;

                SerializedMessage message;
                bool taken = true;
                bool has_more = true;
                const Result taken_result = subscription->Take(&message, &taken, &has_more);
                EXPECT_EQ(ErrorCode::kNotInitialized, taken_result.code)
                    << taken_result.code_name() << ": " << taken_result.message;
                EXPECT_FALSE(taken);
                EXPECT_FALSE(has_more);

                EXPECT_EQ(ErrorCode::kNotInitialized, guard_condition->Trigger().code);
                EXPECT_FALSE(guard_condition->TakeTrigger());

                // Accessors keep the values the objects were created with.
                EXPECT_EQ(topic_name, publisher->TopicName());
                EXPECT_TRUE(qos == publisher->GetQos());
                EXPECT_EQ(std::string(kTopic), subscription->TopicName());
                EXPECT_EQ(std::string(kTypeName), subscription->ExpectedTypeName());
                EXPECT_EQ(std::string(kSchemaHash), subscription->ExpectedSchemaHash());

                // Destroy in the reverse order of creation: no entity may depend on another.
                wait_set.reset();
                guard_condition.reset();
                subscription.reset();
                publisher.reset();

                const Result shutdown = backend().Shutdown();
                EXPECT_TRUE(shutdown) << shutdown.code_name() << ": " << shutdown.message;
                EXPECT_TRUE(backend().Shutdown());
            }

            // (i) Best effort semantics: nothing matched, Publish() still returns Ok and does
            // not block.
            TEST_P(BackendContractTest, PublishWithoutSubscriberDoesNotBlock)
            {
                ASSERT_TRUE(backend().Init(BackendOptions{}));
                std::unique_ptr<Participant> participant = NewParticipant();
                ASSERT_NE(nullptr, participant);

                std::unique_ptr<Publisher> publisher;
                ASSERT_TRUE(participant->CreatePublisher(kTopic, kTypeName, kSchemaHash, Qos{}, &publisher));
                EXPECT_EQ(std::size_t{0}, publisher->MatchedSubscriptions());

                const auto start = std::chrono::steady_clock::now();
                for (std::int64_t sequence = 0; sequence < 8; ++sequence)
                {
                    const Result published = publisher->Publish(MakeSample(sequence));
                    ASSERT_TRUE(published) << published.code_name() << ": " << published.message;
                }
                const auto elapsed =
                    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start)
                        .count();
                EXPECT_LT(elapsed, 2000) << "Publish() blocked for " << elapsed << " ms without a matched subscription";
            }

        } // namespace testing
    } // namespace rmw
} // namespace astra
