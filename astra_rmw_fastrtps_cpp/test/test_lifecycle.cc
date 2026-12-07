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
#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <fastdds/dds/core/status/StatusMask.hpp>
#include <fastdds/dds/domain/DomainParticipant.hpp>
#include <fastdds/dds/domain/DomainParticipantFactory.hpp>
#include <fastdds/dds/publisher/DataWriter.hpp>
#include <fastdds/dds/publisher/Publisher.hpp>
#include <fastdds/dds/publisher/qos/DataWriterQos.hpp>
#include <fastdds/dds/topic/Topic.hpp>
#include <fastdds/dds/topic/TypeSupport.hpp>
#include <fastdds/dds/topic/qos/TopicQos.hpp>

#include "astra/rmw/guard_condition.hpp"
#include "astra/rmw/log_sink.hpp"
#include "astra/rmw/participant.hpp"
#include "astra/rmw/publisher.hpp"
#include "astra/rmw/qos.hpp"
#include "astra/rmw/subscription.hpp"
#include "astra/rmw/types.hpp"
#include "astra/rmw/wait_set.hpp"
#include "astra/rmw_fastrtps/backend.hpp"
#include "astra/rmw_fastrtps/detail/backend.hpp"
#include "astra/rmw_fastrtps/detail/subscription.hpp"
#include "astra/rmw_fastrtps/detail/topic_naming.hpp"
#include "astra/rmw_fastrtps/detail/wire_message.hpp"

namespace
{

    using astra::rmw::BackendOptions;
    using astra::rmw::ErrorCode;
    using astra::rmw::GuardCondition;
    using astra::rmw::LogSink;
    using astra::rmw::Participant;
    using astra::rmw::Publisher;
    using astra::rmw::Qos;
    using astra::rmw::Result;
    using astra::rmw::SerializedMessage;
    using astra::rmw::Subscription;
    using astra::rmw::WaitSet;
    using astra::rmw::fastrtps::EncodeTopicName;
    using astra::rmw::fastrtps::FastddsBackend;
    using astra::rmw::fastrtps::FastddsSubscription;
    using astra::rmw::fastrtps::kDdsTypeName;
    using astra::rmw::fastrtps::kWireFlagProtobufPayload;
    using astra::rmw::fastrtps::kWireVersionMajor;
    using astra::rmw::fastrtps::WireMessage;
    using astra::rmw::fastrtps::WireMessageType;

    constexpr char kTopic[] = "/fd/lifecycle/state";
    constexpr char kTypeName[] = "astra.test.fastrtps_cpp.v1.LifecycleState";
    constexpr char kSchemaHash[] = "0123456789abcdef0123456789abcdef";
    constexpr char kOtherSchemaHash[] = "fedcba9876543210fedcba9876543210";
    constexpr std::chrono::milliseconds kDeliveryBudget(3000);
    constexpr std::chrono::milliseconds kDropWindow(3000);
    constexpr std::chrono::milliseconds kPoll(10);

    SerializedMessage MakeMessage(std::int64_t sequence, const std::string& schema_hash)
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

    /// A recorded diagnostic, so a case can assert on the sink without printing.
    struct SinkRecorder
    {
        std::vector<std::string> messages;
    };

    void RecordSink(void* user_data, int level, const char* message)
    {
        static_cast<void>(level);
        auto* recorder = static_cast<SinkRecorder*>(user_data);
        if (recorder != nullptr && message != nullptr)
        {
            recorder->messages.emplace_back(message);
        }
    }

    std::unique_ptr<Participant> NewParticipant(FastddsBackend& backend, SinkRecorder* recorder, const char* domain)
    {
        BackendOptions options;
        options.domain = domain;
        if (recorder != nullptr)
        {
            options.log_sink.log = &RecordSink;
            options.log_sink.user_data = recorder;
        }
        const Result initialized = backend.Init(options);
        if (!initialized)
        {
            ADD_FAILURE() << "Init() failed: " << initialized.code_name() << ": " << initialized.message;
            return nullptr;
        }
        std::unique_ptr<Participant> participant;
        const Result created = backend.CreateParticipant(&participant);
        if (!created || participant == nullptr)
        {
            ADD_FAILURE() << "CreateParticipant() failed: " << created.code_name() << ": " << created.message;
            return nullptr;
        }
        return participant;
    }

} // namespace

TEST(FastddsLifecycle, RejectsAnUnusableDomain)
{
    FastddsBackend backend;
    BackendOptions options;
    options.domain = "not-a-domain";
    const Result result = backend.Init(options);
    EXPECT_EQ(ErrorCode::kInvalidArgument, result.code);
    EXPECT_FALSE(result.message.empty());
    EXPECT_EQ(0U, result.message.rfind("astra_rmw_fastrtps: ", 0));
    EXPECT_FALSE(backend.IsInitialized());
}

TEST(FastddsLifecycle, PreInitAndNullOutputsAreRejected)
{
    FastddsBackend backend;
    std::unique_ptr<Participant> before_init;
    const Result premature = backend.CreateParticipant(&before_init);
    EXPECT_EQ(ErrorCode::kNotInitialized, premature.code);
    EXPECT_EQ(nullptr, before_init);

    EXPECT_EQ(ErrorCode::kInvalidArgument, backend.CreateParticipant(nullptr).code);

    ASSERT_TRUE(backend.Init(BackendOptions{}));
    std::unique_ptr<Participant> participant;
    ASSERT_TRUE(backend.CreateParticipant(&participant));
    ASSERT_NE(nullptr, participant.get());

    EXPECT_EQ(ErrorCode::kInvalidArgument,
              participant->CreatePublisher("", kTypeName, kSchemaHash, Qos{}, nullptr).code);
    EXPECT_EQ(ErrorCode::kInvalidArgument,
              participant->CreateSubscription(kTopic, kTypeName, kSchemaHash, Qos{}, 0, nullptr).code);
    EXPECT_EQ(ErrorCode::kInvalidArgument, participant->GetTopicNamesAndTypes(nullptr).code);
}

// The stack sample in Publish() must not be retained: Fast DDS serializes inside
// write(), so the sample can die at the end of the call (docs/design §3.3.3 #12).
TEST(FastddsLifecycle, PublishDoesNotRetainTheSample)
{
    FastddsBackend backend;
    std::unique_ptr<Participant> participant = NewParticipant(backend, nullptr, "51");
    ASSERT_NE(nullptr, participant);

    std::unique_ptr<Publisher> publisher;
    std::unique_ptr<Subscription> subscription;
    ASSERT_TRUE(participant->CreatePublisher(kTopic, kTypeName, kSchemaHash, Qos{}, &publisher));
    ASSERT_TRUE(participant->CreateSubscription(kTopic, kTypeName, kSchemaHash, Qos{}, 16, &subscription));

    std::unique_ptr<WaitSet> wait_set;
    ASSERT_TRUE(participant->CreateWaitSet(&wait_set));
    ASSERT_TRUE(wait_set->AddSubscription(subscription.get()));

    const auto deadline = std::chrono::steady_clock::now() + kDeliveryBudget;
    std::int64_t received = 0;
    for (std::int64_t sequence = 1; sequence <= 5; ++sequence)
    {
        const Result published = publisher->Publish(MakeMessage(sequence, kSchemaHash));
        ASSERT_TRUE(published) << published.code_name() << ": " << published.message;

        for (;;)
        {
            const TakeOutcome outcome = TakeOnce(*subscription);
            ASSERT_TRUE(outcome.result) << outcome.result.code_name() << ": " << outcome.result.message;
            if (outcome.taken)
            {
                EXPECT_EQ(sequence, outcome.message.sequence_number);
                EXPECT_EQ(MakeMessage(sequence, kSchemaHash).payload, outcome.message.payload);
                ++received;
                break;
            }
            ASSERT_LT(std::chrono::steady_clock::now(), deadline) << "sample " << sequence << " lost";
            std::size_t ready = 0;
            const Result waited = wait_set->Wait(20000000, &ready); // 20 ms
            if (!waited && waited.code != ErrorCode::kTimeout)
            {
                FAIL() << waited.code_name() << ": " << waited.message;
            }
        }
    }
    EXPECT_EQ(5, received);
}

TEST(FastddsLifecycle, SchemaMismatchIsDroppedCountedAndLoggedOnce)
{
    FastddsBackend backend;
    SinkRecorder recorder;
    std::unique_ptr<Participant> participant = NewParticipant(backend, &recorder, "52");
    ASSERT_NE(nullptr, participant);

    std::unique_ptr<Publisher> publisher;
    std::unique_ptr<Subscription> subscription;
    ASSERT_TRUE(participant->CreatePublisher(kTopic, kTypeName, kSchemaHash, Qos{}, &publisher));
    ASSERT_TRUE(participant->CreateSubscription(kTopic, kTypeName, kSchemaHash, Qos{}, 8, &subscription));

    auto* internal = dynamic_cast<FastddsSubscription*>(subscription.get());
    ASSERT_NE(nullptr, internal);

    ASSERT_TRUE(publisher->Publish(MakeMessage(1, kOtherSchemaHash)));
    ASSERT_TRUE(publisher->Publish(MakeMessage(2, kOtherSchemaHash)));

    const auto deadline = std::chrono::steady_clock::now() + kDropWindow;
    for (;;)
    {
        const TakeOutcome outcome = TakeOnce(*subscription);
        ASSERT_TRUE(outcome.result) << outcome.result.code_name() << ": " << outcome.result.message;
        EXPECT_FALSE(outcome.taken) << "a foreign schema_hash must never be delivered";
        if (internal->Drops().schema_mismatch >= 2)
        {
            break;
        }
        ASSERT_LT(std::chrono::steady_clock::now(), deadline) << "the foreign samples never arrived";
        std::this_thread::sleep_for(kPoll);
    }

    EXPECT_EQ(2U, internal->Drops().schema_mismatch);
    EXPECT_EQ(0U, internal->Drops().type_name_mismatch);
    EXPECT_EQ(1U, recorder.messages.size()) << "the drop is reported once per topic and reason";
    ASSERT_FALSE(recorder.messages.empty());
    EXPECT_NE(std::string::npos, recorder.messages.front().find("schema_hash"));

    // The drop is per sample, not a broken subscription.
    ASSERT_TRUE(publisher->Publish(MakeMessage(3, kSchemaHash)));
    const auto delivery_deadline = std::chrono::steady_clock::now() + kDeliveryBudget;
    for (;;)
    {
        const TakeOutcome outcome = TakeOnce(*subscription);
        ASSERT_TRUE(outcome.result) << outcome.result.code_name() << ": " << outcome.result.message;
        if (outcome.taken)
        {
            EXPECT_EQ(3, outcome.message.sequence_number);
            break;
        }
        ASSERT_LT(std::chrono::steady_clock::now(), delivery_deadline)
            << "the subscription stopped working after a dropped sample";
        std::this_thread::sleep_for(kPoll);
    }
}

// A sample with a foreign major version is dropped exactly like a schema
// mismatch (docs/02-wire-protocol.md §8). The publisher of this test writes the
// envelope directly so it can produce a version no astra publisher would emit.
TEST(FastddsLifecycle, VersionMismatchIsDroppedAndCounted)
{
    FastddsBackend backend;
    SinkRecorder recorder;
    std::unique_ptr<Participant> participant = NewParticipant(backend, &recorder, "53");
    ASSERT_NE(nullptr, participant);

    std::unique_ptr<Subscription> subscription;
    ASSERT_TRUE(participant->CreateSubscription(kTopic, kTypeName, kSchemaHash, Qos{}, 8, &subscription));
    auto* internal = dynamic_cast<FastddsSubscription*>(subscription.get());
    ASSERT_NE(nullptr, internal);

    std::string dds_name;
    ASSERT_TRUE(EncodeTopicName(kTopic, kSchemaHash, &dds_name));

    using eprosima::fastdds::dds::DataWriter;
    using eprosima::fastdds::dds::DataWriterQos;
    using eprosima::fastdds::dds::DomainParticipantFactory;
    using eprosima::fastdds::dds::DomainParticipantQos;
    using eprosima::fastdds::dds::PublisherQos;
    using eprosima::fastdds::dds::StatusMask;
    using eprosima::fastdds::dds::TopicQos;
    using eprosima::fastdds::dds::TypeSupport;

    auto* factory = DomainParticipantFactory::get_instance();
    auto* raw_participant = factory->create_participant(53, DomainParticipantQos(), nullptr, StatusMask::none());
    ASSERT_NE(nullptr, raw_participant);
    TypeSupport support(new WireMessageType());
    ASSERT_EQ(eprosima::fastrtps::types::ReturnCode_t::RETCODE_OK,
              raw_participant->register_type(support, kDdsTypeName));
    auto* topic = raw_participant->create_topic(dds_name, kDdsTypeName, TopicQos(), nullptr, StatusMask::none());
    ASSERT_NE(nullptr, topic);
    auto* raw_publisher = raw_participant->create_publisher(PublisherQos(), nullptr, StatusMask::none());
    ASSERT_NE(nullptr, raw_publisher);
    DataWriter* writer = raw_publisher->create_datawriter(topic, DataWriterQos(), nullptr, StatusMask::none());
    ASSERT_NE(nullptr, writer);

    WireMessage wire;
    wire.version_major = static_cast<std::uint8_t>(kWireVersionMajor + 6);
    wire.version_minor = 0;
    wire.type_name = kTypeName;
    wire.schema_hash = kSchemaHash;
    wire.flags = kWireFlagProtobufPayload;
    wire.sequence_number = 99;
    wire.payload = {0x01};

    // VOLATILE writers drop samples written before the reader matched, so the
    // foreign sample is written until the subscription has observed (and dropped)
    // it instead of being written once into a race.
    const auto deadline = std::chrono::steady_clock::now() + kDropWindow;
    for (;;)
    {
        ASSERT_TRUE(writer->write(&wire));
        const TakeOutcome outcome = TakeOnce(*subscription);
        ASSERT_TRUE(outcome.result) << outcome.result.code_name() << ": " << outcome.result.message;
        EXPECT_FALSE(outcome.taken) << "a foreign wire version must never be delivered";
        if (internal->Drops().version_mismatch >= 1)
        {
            break;
        }
        ASSERT_LT(std::chrono::steady_clock::now(), deadline) << "the foreign version never arrived";
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    // At least one, not exactly one: the loop retries until a drop is observed, and a Take()
    // drains the reader, so two writes may land in one drain and be counted twice. What is
    // exact is the *report*: one warning per (topic, reason), whatever the sample count.
    EXPECT_GE(internal->Drops().version_mismatch, 1U);
    EXPECT_EQ(1U, recorder.messages.size());
    EXPECT_NE(std::string::npos, recorder.messages.front().find("version"));

    static_cast<void>(factory->delete_participant(raw_participant));
}

TEST(FastddsLifecycle, EntitiesOutliveTheirParticipant)
{
    FastddsBackend backend;
    std::unique_ptr<Participant> participant = NewParticipant(backend, nullptr, "54");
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
    const Result waited = wait_set->Wait(10000000, &ready);
    EXPECT_EQ(ErrorCode::kNotInitialized, waited.code) << waited.code_name() << ": " << waited.message;
    EXPECT_EQ(ErrorCode::kNotInitialized, publisher->Publish(MakeMessage(4, kSchemaHash)).code);

    SerializedMessage message;
    bool taken = true;
    bool has_more = true;
    const Result taken_result = subscription->Take(&message, &taken, &has_more);
    EXPECT_EQ(ErrorCode::kNotInitialized, taken_result.code);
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

    EXPECT_TRUE(backend.Shutdown());
    EXPECT_TRUE(backend.Shutdown()) << "Shutdown() must be idempotent";
}

TEST(FastddsLifecycle, BlockedWaitIsReleasedByParticipantDestruction)
{
    FastddsBackend backend;
    std::unique_ptr<Participant> participant = NewParticipant(backend, nullptr, "55");
    ASSERT_NE(nullptr, participant);

    std::unique_ptr<Subscription> subscription;
    ASSERT_TRUE(participant->CreateSubscription(kTopic, kTypeName, kSchemaHash, Qos{}, 8, &subscription));
    std::unique_ptr<WaitSet> wait_set;
    ASSERT_TRUE(participant->CreateWaitSet(&wait_set));
    ASSERT_TRUE(wait_set->AddSubscription(subscription.get()));

    Result blocked = Result::Error(ErrorCode::kOk, "Wait() was never entered");
    std::thread waiter(
        [&wait_set, &blocked]()
        {
            std::size_t ready = 0;
            blocked = wait_set->Wait(-1, &ready);
        });

    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    participant.reset();
    waiter.join();

    EXPECT_EQ(ErrorCode::kNotInitialized, blocked.code) << blocked.code_name() << ": " << blocked.message;
}