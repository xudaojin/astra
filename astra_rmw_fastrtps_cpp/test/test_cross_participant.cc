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
 * @date    2026-12-05
 *****************************************************************************/
// Two participants of one process, one writer, one reader: the transport view this
// backend is built on (docs/design/astra_rmw_fastrtps_cpp.md §3.3.3 #13 and §8.7).
//
// The case exists because astra_rclcpp's intra-process path publishes over the wire only
// when MatchedSubscriptions() reports a peer (astra_rclcpp/src/publisher.cc:
// transport_needed()). A backend whose match count and whose samples stay inside the
// process makes that path deliver to nobody, and the failure then shows up one module
// away from its cause -- so the count and the sample are pinned here, at the layer that
// owns them, without rcl or rclcpp in the loop.

#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "astra/rmw/log_sink.hpp"
#include "astra/rmw/participant.hpp"
#include "astra/rmw/publisher.hpp"
#include "astra/rmw/qos.hpp"
#include "astra/rmw/subscription.hpp"
#include "astra/rmw/types.hpp"
#include "astra/rmw_fastrtps/backend.hpp"
#include "astra/rmw_fastrtps/detail/backend.hpp"

namespace
{

    using astra::rmw::BackendOptions;
    using astra::rmw::EndpointCounts;
    using astra::rmw::EndpointInfo;
    using astra::rmw::Participant;
    using astra::rmw::ParticipantInfo;
    using astra::rmw::Publisher;
    using astra::rmw::Qos;
    using astra::rmw::Result;
    using astra::rmw::SerializedMessage;
    using astra::rmw::Subscription;
    using astra::rmw::TopicNameAndType;
    using astra::rmw::fastrtps::FastddsBackend;

    /// A domain of this file alone (the contract suite uses 41-44, the lifecycle cases 51-55).
    constexpr char kDomain[] = "57";
    constexpr char kTopic[] = "/fd/cross_participant/state";
    constexpr char kTypeName[] = "astra.test.fastrtps_cpp.v1.CrossParticipantState";
    constexpr char kSchemaHash[] = "5f3c8d2a91b46e0c7d18af5294e6b30d";
    constexpr std::chrono::milliseconds kMatchBudget(8000);
    constexpr std::chrono::milliseconds kDeliveryBudget(8000);
    constexpr std::chrono::milliseconds kForgetBudget(8000);
    constexpr std::chrono::milliseconds kPoll(10);

    SerializedMessage MakeMessage(std::int64_t sequence)
    {
        SerializedMessage message;
        message.type_name = kTypeName;
        message.schema_hash = kSchemaHash;
        message.payload = {0x08, static_cast<std::uint8_t>(sequence), 0xFF, 0x7F};
        message.sequence_number = sequence;
        message.stamp_sec = 1700000000 + sequence;
        message.stamp_nanosec = 123456789;
        return message;
    }

    /// Poll @p predicate until it holds or @p budget expires.
    template <typename Predicate>
    bool WaitFor(Predicate predicate, std::chrono::milliseconds budget)
    {
        const auto deadline = std::chrono::steady_clock::now() + budget;
        for (;;)
        {
            if (predicate())
            {
                return true;
            }
            if (std::chrono::steady_clock::now() >= deadline)
            {
                return predicate();
            }
            std::this_thread::sleep_for(kPoll);
        }
    }

    std::unique_ptr<Participant> NewParticipant(FastddsBackend& backend)
    {
        BackendOptions options;
        options.domain = kDomain;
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

// The delivered sample is the property; the matched count is what makes a publish write the
// wire at all, so both are asserted, before and after the reader is gone.
TEST(FastddsCrossParticipant, DeliversToAReaderOfAnotherParticipant)
{
    FastddsBackend backend;
    std::unique_ptr<Participant> writer_side = NewParticipant(backend);
    ASSERT_NE(nullptr, writer_side);
    std::unique_ptr<Participant> reader_side = NewParticipant(backend);
    ASSERT_NE(nullptr, reader_side);

    std::unique_ptr<Publisher> publisher;
    ASSERT_TRUE(writer_side->CreatePublisher(kTopic, kTypeName, kSchemaHash, Qos{}, &publisher));
    std::unique_ptr<Subscription> subscription;
    ASSERT_TRUE(reader_side->CreateSubscription(kTopic, kTypeName, kSchemaHash, Qos{}, 8, &subscription));

    // The writer reports the reader of the *other* participant, and it starts from zero: a
    // count that is zero from the first call on is the symptom of a match that only lives in
    // the process (docs/design §8.7).
    ASSERT_TRUE(WaitFor([&publisher] { return publisher->MatchedSubscriptions() > 0; }, kMatchBudget))
        << "the writer never reported the reader of the other participant (matched="
        << publisher->MatchedSubscriptions() << ")";
    EXPECT_TRUE(WaitFor([&subscription] { return subscription->MatchedPublishers() > 0; }, kMatchBudget))
        << "the reader never reported the writer of the other participant (matched="
        << subscription->MatchedPublishers() << ")";

    // A volatile reader only sees what was written after the match, so the first sample may
    // legitimately be lost; the case keeps publishing until one arrives.
    std::int64_t delivered = 0;
    const auto deadline = std::chrono::steady_clock::now() + kDeliveryBudget;
    for (std::int64_t sequence = 1; sequence <= 200 && std::chrono::steady_clock::now() < deadline; ++sequence)
    {
        const Result published = publisher->Publish(MakeMessage(sequence));
        ASSERT_TRUE(published) << published.code_name() << ": " << published.message;
        SerializedMessage taken;
        bool has_sample = false;
        bool has_more = false;
        const Result result = subscription->Take(&taken, &has_sample, &has_more);
        ASSERT_TRUE(result) << result.code_name() << ": " << result.message;
        if (has_sample)
        {
            // The samples that were written before the match may be gone (VOLATILE), but what
            // does arrive is exactly what was published: same sequence number, same payload,
            // same identity.
            EXPECT_GT(taken.sequence_number, 0);
            EXPECT_LT(taken.sequence_number, sequence + 1) << "the reader saw a sample that was never published";
            EXPECT_EQ(MakeMessage(taken.sequence_number).payload, taken.payload);
            EXPECT_EQ(std::string(kTypeName), taken.type_name);
            EXPECT_EQ(std::string(kSchemaHash), taken.schema_hash);
            delivered = taken.sequence_number;
            break;
        }
        std::this_thread::sleep_for(kPoll);
    }
    ASSERT_GT(delivered, 0) << "the reader of the other participant received nothing over the transport";

    // Let the domain settle before the two participants are torn down back to back: Fast DDS
    // dispatches peer discovery on a receiver thread that the participants of one process share
    // and that runs into a participant being deleted if a peer's dispose arrives at that
    // moment (docs/design §8.7). The window only exists because this case destroys two
    // participants of one domain within microseconds; an application that tears its contexts
    // down one after another does not close that gap, and the case therefore does not rely on
    // it either: the settle is part of the case, not of the backend.
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    // Tearing the reader down drops the match again: a count that never falls back would make
    // a publisher write to a peer that is gone.
    subscription.reset();
    EXPECT_TRUE(WaitFor([&publisher] { return publisher->MatchedSubscriptions() == 0; }, kForgetBudget))
        << "the writer still reports a destroyed reader (matched=" << publisher->MatchedSubscriptions() << ")";
}

// The same two participants through the graph queries, which is how a tool sees them:
// one topic, one writer, one reader, and a second participant in the participant view.
TEST(FastddsCrossParticipant, GraphQueriesSeeTheOtherParticipant)
{
    FastddsBackend backend;
    std::unique_ptr<Participant> owner = NewParticipant(backend);
    ASSERT_NE(nullptr, owner);
    std::unique_ptr<Participant> observer = NewParticipant(backend);
    ASSERT_NE(nullptr, observer);

    std::unique_ptr<Publisher> publisher;
    ASSERT_TRUE(owner->CreatePublisher(kTopic, kTypeName, kSchemaHash, Qos{}, &publisher));
    std::unique_ptr<Subscription> subscription;
    ASSERT_TRUE(owner->CreateSubscription(kTopic, kTypeName, kSchemaHash, Qos{}, 8, &subscription));

    EndpointCounts counts;
    ASSERT_TRUE(WaitFor(
        [&observer, &counts]
        {
            return observer->CountEndpoints(kTopic, &counts) && counts.publishers == 1 && counts.subscribers == 1;
        },
        kMatchBudget))
        << "the graph of the observer did not show 1/1 endpoints (last: " << counts.publishers << "/"
        << counts.subscribers << ")";

    std::vector<TopicNameAndType> topics;
    ASSERT_TRUE(observer->GetTopicNamesAndTypes(&topics));
    bool listed = false;
    for (const TopicNameAndType& topic : topics)
    {
        if (topic.name == kTopic)
        {
            listed = true;
            EXPECT_EQ(std::string(kTypeName), topic.type_name) << "the topic must carry its business type";
            EXPECT_EQ(std::string(kSchemaHash), topic.schema_hash);
        }
    }
    EXPECT_TRUE(listed) << "topic '" << kTopic << "' is missing from the graph of the observer";

    std::vector<EndpointInfo> endpoints;
    ASSERT_TRUE(observer->GetEndpointInfo(kTopic, &endpoints));
    ASSERT_EQ(2U, endpoints.size()) << "the graph must report the writer and the reader of the owner";
    for (const EndpointInfo& endpoint : endpoints)
    {
        EXPECT_FALSE(endpoint.guid.empty());
        EXPECT_EQ(std::string(kTypeName), endpoint.type_name)
            << "an endpoint must report the business type it publishes";
        EXPECT_EQ(std::string(kSchemaHash), endpoint.schema_hash);
    }

    std::vector<ParticipantInfo> participants;
    ASSERT_TRUE(observer->GetParticipants(&participants));
    EXPECT_GE(participants.size(), 2U) << "the participant view must hold the owner and the observer";
    for (const ParticipantInfo& participant : participants)
    {
        EXPECT_FALSE(participant.guid.empty());
    }

    // Destroying the owner takes its endpoints and the owner itself out of the view.
    publisher.reset();
    subscription.reset();
    owner.reset();
    EXPECT_TRUE(WaitFor(
        [&observer, &counts, &topics, &participants]
        {
            if (!observer->CountEndpoints(kTopic, &counts) || counts.publishers != 0 || counts.subscribers != 0)
            {
                return false;
            }
            if (!observer->GetTopicNamesAndTypes(&topics) || !observer->GetParticipants(&participants))
            {
                return false;
            }
            for (const TopicNameAndType& topic : topics)
            {
                if (topic.name == kTopic)
                {
                    return false;
                }
            }
            return participants.size() == 1;
        },
        kForgetBudget))
        << "the graph still reports the destroyed participant (counts: " << counts.publishers << "/"
        << counts.subscribers << ", participants: " << participants.size() << ")";
}

// The graph of a participant also knows the endpoints it created itself (a participant is
// never told about its own writers and readers by discovery), and a topic nobody carries is
// an empty answer rather than kNotFound (astra_rmw participant.hpp).
TEST(FastddsCrossParticipant, GraphSeesOwnEndpointsAndAnswersEmptyForAnUnknownTopic)
{
    FastddsBackend backend;
    std::unique_ptr<Participant> participant = NewParticipant(backend);
    ASSERT_NE(nullptr, participant);

    std::unique_ptr<Publisher> publisher;
    ASSERT_TRUE(participant->CreatePublisher(kTopic, kTypeName, kSchemaHash, Qos{}, &publisher));

    std::vector<EndpointInfo> endpoints;
    ASSERT_TRUE(participant->GetEndpointInfo(kTopic, &endpoints));
    ASSERT_EQ(1U, endpoints.size());
    EXPECT_EQ(std::string(kTypeName), endpoints.front().type_name);
    EXPECT_TRUE(endpoints.front().is_publisher);

    // The empty answer for a topic nobody carries is a success, not kNotFound.
    std::vector<EndpointInfo> none;
    ASSERT_TRUE(participant->GetEndpointInfo("/fd/cross_participant/nobody", &none));
    EXPECT_TRUE(none.empty());

    EndpointCounts counts;
    ASSERT_TRUE(participant->CountEndpoints("/fd/cross_participant/nobody", &counts));
    EXPECT_EQ(0U, counts.publishers);
    EXPECT_EQ(0U, counts.subscribers);
}
