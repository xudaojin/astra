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
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "astra/rmw/backend.hpp"
#include "astra/rmw/guard_condition.hpp"
#include "astra/rmw/log_sink.hpp"
#include "astra/rmw/participant.hpp"
#include "astra/rmw/publisher.hpp"
#include "astra/rmw/qos.hpp"
#include "astra/rmw/subscription.hpp"
#include "astra/rmw/types.hpp"
#include "astra/rmw/wait_set.hpp"
#include "test/fake_backend.hpp"

namespace
{

    using astra::rmw::Backend;
    using astra::rmw::BackendOptions;
    using astra::rmw::ErrorCode;
    using astra::rmw::LogSink;
    using astra::rmw::Participant;
    using astra::rmw::Publisher;
    using astra::rmw::Qos;
    using astra::rmw::Result;
    using astra::rmw::SerializedMessage;
    using astra::rmw::Subscription;

    const char* const kTopic = "/fake/topic";
    const char* const kTypeName = "astra.msg.v1.VehicleState";
    const char* const kSchemaHash = "0123456789abcdef0123456789abcdef";
    const char* const kForeignSchemaHash = "ffffffffffffffffffffffffffffffff";

    /// A LogSink that records instead of printing: the backend must use it for every
    /// diagnostic (it has no printf of its own; that is a reviewed property of
    /// test/fake_backend.cc, and this test proves the observable half of it).
    struct SinkCapture
    {
        std::vector<std::string> messages;
        std::vector<int> severities;
    };

    void CaptureSink(void* user_data, int severity, const char* message)
    {
        auto* capture = static_cast<SinkCapture*>(user_data);
        if (capture == nullptr)
        {
            return;
        }
        capture->messages.emplace_back(message == nullptr ? "" : message);
        capture->severities.push_back(severity);
    }

    std::unique_ptr<Backend> MakeInitializedBackend(const LogSink& sink)
    {
        std::unique_ptr<Backend> backend = astra::rmw::fake::MakeFakeBackend();
        if (backend == nullptr)
        {
            return nullptr;
        }
        BackendOptions options;
        options.log_sink = sink;
        if (!backend->Init(options))
        {
            return nullptr;
        }
        return backend;
    }

    SerializedMessage MakeSample(std::int64_t sequence, const char* schema_hash)
    {
        SerializedMessage message;
        message.type_name = kTypeName;
        message.schema_hash = schema_hash;
        message.payload = {0x08, 0x01};
        message.sequence_number = sequence;
        return message;
    }

    TEST(FakeBackendTest, SchemaMismatchIsReportedOnceThroughTheLogSink)
    {
        SinkCapture capture;
        LogSink sink;
        sink.log = &CaptureSink;
        sink.user_data = &capture;

        std::unique_ptr<Backend> backend = MakeInitializedBackend(sink);
        ASSERT_NE(nullptr, backend.get());

        std::unique_ptr<Participant> participant;
        ASSERT_TRUE(backend->CreateParticipant(&participant));
        ASSERT_NE(nullptr, participant.get());

        std::unique_ptr<Publisher> publisher;
        std::unique_ptr<Subscription> subscription;
        ASSERT_TRUE(participant->CreatePublisher(kTopic, kTypeName, kSchemaHash, Qos{}, &publisher));
        ASSERT_TRUE(participant->CreateSubscription(kTopic, kTypeName, kSchemaHash, Qos{}, 4, &subscription));

        const SerializedMessage foreign = MakeSample(1, kForeignSchemaHash);
        ASSERT_TRUE(publisher->Publish(foreign));
        ASSERT_EQ(1u, capture.messages.size()) << "a dropped sample must be reported once";
        EXPECT_EQ(2, capture.severities.at(0)) << "documented severity scale: 2 is a warning";
        EXPECT_NE(std::string::npos, capture.messages.at(0).find("schema_hash"));

        // Once per topic, never a flood.
        ASSERT_TRUE(publisher->Publish(foreign));
        EXPECT_EQ(1u, capture.messages.size());

        SerializedMessage received;
        bool taken = true;
        bool has_more = true;
        ASSERT_TRUE(subscription->Take(&received, &taken, &has_more));
        EXPECT_FALSE(taken);
    }

    TEST(FakeBackendTest, WithoutASinkDroppedSamplesStaySilent)
    {
        std::unique_ptr<Backend> backend = MakeInitializedBackend(LogSink{});
        ASSERT_NE(nullptr, backend.get());

        std::unique_ptr<Participant> participant;
        ASSERT_TRUE(backend->CreateParticipant(&participant));
        std::unique_ptr<Publisher> publisher;
        std::unique_ptr<Subscription> subscription;
        ASSERT_TRUE(participant->CreatePublisher(kTopic, kTypeName, kSchemaHash, Qos{}, &publisher));
        ASSERT_TRUE(participant->CreateSubscription(kTopic, kTypeName, kSchemaHash, Qos{}, 4, &subscription));

        EXPECT_TRUE(publisher->Publish(MakeSample(1, kForeignSchemaHash)));

        SerializedMessage received;
        bool taken = true;
        bool has_more = true;
        EXPECT_TRUE(subscription->Take(&received, &taken, &has_more));
        EXPECT_FALSE(taken);
    }

    TEST(FakeBackendTest, KeepLastDropsTheOldestSamples)
    {
        std::unique_ptr<Backend> backend = MakeInitializedBackend(LogSink{});
        ASSERT_NE(nullptr, backend.get());

        std::unique_ptr<Participant> participant;
        ASSERT_TRUE(backend->CreateParticipant(&participant));
        std::unique_ptr<Publisher> publisher;
        std::unique_ptr<Subscription> subscription;
        ASSERT_TRUE(participant->CreatePublisher(kTopic, kTypeName, kSchemaHash, Qos{}, &publisher));
        ASSERT_TRUE(participant->CreateSubscription(kTopic, kTypeName, kSchemaHash, Qos{}, 3, &subscription));

        for (std::int64_t sequence = 0; sequence < 5; ++sequence)
        {
            ASSERT_TRUE(publisher->Publish(MakeSample(sequence, kSchemaHash)));
        }

        for (std::int64_t expected = 2; expected < 5; ++expected)
        {
            SerializedMessage received;
            bool taken = false;
            bool has_more = false;
            ASSERT_TRUE(subscription->Take(&received, &taken, &has_more));
            ASSERT_TRUE(taken);
            EXPECT_EQ(expected, received.sequence_number);
            EXPECT_EQ(expected != 4, has_more);
        }

        SerializedMessage empty;
        bool taken = true;
        bool has_more = true;
        ASSERT_TRUE(subscription->Take(&empty, &taken, &has_more));
        EXPECT_FALSE(taken);
        EXPECT_FALSE(has_more);
    }

    TEST(FakeBackendTest, MalformedPublishIsRejected)
    {
        std::unique_ptr<Backend> backend = MakeInitializedBackend(LogSink{});
        ASSERT_NE(nullptr, backend.get());

        std::unique_ptr<Participant> participant;
        ASSERT_TRUE(backend->CreateParticipant(&participant));
        std::unique_ptr<Publisher> publisher;
        ASSERT_TRUE(participant->CreatePublisher(kTopic, kTypeName, kSchemaHash, Qos{}, &publisher));

        SerializedMessage no_type = MakeSample(1, kSchemaHash);
        no_type.type_name.clear();
        const Result result = publisher->Publish(no_type);
        EXPECT_EQ(ErrorCode::kInvalidArgument, result.code);
        EXPECT_FALSE(result.message.empty());
    }

    TEST(FakeBackendTest, TwoBackendInstancesDoNotShareTopics)
    {
        std::unique_ptr<Backend> first = MakeInitializedBackend(LogSink{});
        ASSERT_NE(nullptr, first.get());
        std::unique_ptr<Backend> second = MakeInitializedBackend(LogSink{});
        ASSERT_NE(nullptr, second.get());

        std::unique_ptr<Participant> publishing_participant;
        std::unique_ptr<Participant> subscribing_participant;
        ASSERT_TRUE(first->CreateParticipant(&publishing_participant));
        ASSERT_TRUE(second->CreateParticipant(&subscribing_participant));

        std::unique_ptr<Publisher> publisher;
        std::unique_ptr<Subscription> subscription;
        ASSERT_TRUE(publishing_participant->CreatePublisher(kTopic, kTypeName, kSchemaHash, Qos{}, &publisher));
        ASSERT_TRUE(
            subscribing_participant->CreateSubscription(kTopic, kTypeName, kSchemaHash, Qos{}, 4, &subscription));

        ASSERT_TRUE(publisher->Publish(MakeSample(9, kSchemaHash)));
        std::this_thread::sleep_for(std::chrono::milliseconds(50));

        SerializedMessage received;
        bool taken = true;
        bool has_more = true;
        ASSERT_TRUE(subscription->Take(&received, &taken, &has_more));
        EXPECT_FALSE(taken) << "one backend instance must not deliver into another";
        EXPECT_EQ(0u, publisher->MatchedSubscriptions());
        EXPECT_EQ(0u, subscription->MatchedPublishers());
    }

    TEST(FakeBackendTest, WaitSetRegistrationIsValidated)
    {
        std::unique_ptr<Backend> backend = MakeInitializedBackend(LogSink{});
        ASSERT_NE(nullptr, backend.get());

        std::unique_ptr<Participant> participant;
        ASSERT_TRUE(backend->CreateParticipant(&participant));
        std::unique_ptr<astra::rmw::WaitSet> wait_set;
        std::unique_ptr<astra::rmw::GuardCondition> guard_condition;
        ASSERT_TRUE(participant->CreateWaitSet(&wait_set));
        ASSERT_TRUE(participant->CreateGuardCondition(&guard_condition));

        EXPECT_EQ(ErrorCode::kInvalidArgument, wait_set->AddSubscription(nullptr).code);
        EXPECT_EQ(ErrorCode::kInvalidArgument, wait_set->AddGuardCondition(nullptr).code);
        EXPECT_EQ(ErrorCode::kInvalidArgument, wait_set->Wait(0, nullptr).code);

        ASSERT_TRUE(wait_set->AddGuardCondition(guard_condition.get()));
        EXPECT_EQ(ErrorCode::kAlreadyExists, wait_set->AddGuardCondition(guard_condition.get()).code);
    }

} // namespace
