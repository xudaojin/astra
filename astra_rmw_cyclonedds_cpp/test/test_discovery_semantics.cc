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
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "astra/rmw/backend.hpp"
#include "astra/rmw/participant.hpp"
#include "astra/rmw/publisher.hpp"
#include "astra/rmw/qos.hpp"
#include "astra/rmw/subscription.hpp"
#include "astra/rmw/types.hpp"
#include "astra/rmw_cyclonedds/detail/backend.hpp"

namespace
{

    using astra::rmw::BackendOptions;
    using astra::rmw::EndpointCounts;
    using astra::rmw::ErrorCode;
    using astra::rmw::Participant;
    using astra::rmw::ParticipantInfo;
    using astra::rmw::Publisher;
    using astra::rmw::Qos;
    using astra::rmw::Subscription;
    using astra::rmw::TopicNameAndType;
    using astra::rmw::cyclonedds::CycloneBackend;

    constexpr char kTestDomain[] = "79";
    constexpr char kStateTopic[] = "/vehicle/state";
    constexpr char kCommandTopic[] = "/vehicle/command";
    constexpr char kStateType[] = "astra.test.cyclonedds.v1.VehicleState";
    constexpr char kCommandType[] = "astra.test.cyclonedds.v1.VehicleCommand";
    constexpr char kStateHash[] = "0123456789abcdef0123456789abcdef";
    constexpr char kCommandHash[] = "fedcba9876543210fedcba9876543210";
    constexpr std::chrono::milliseconds kGraphBudget(2000);
    constexpr std::chrono::milliseconds kPollSlice(20);

    const TopicNameAndType* Find(const std::vector<TopicNameAndType>& topics, const std::string& name)
    {
        for (const TopicNameAndType& topic : topics)
        {
            if (topic.name == name)
            {
                return &topic;
            }
        }
        return nullptr;
    }

    bool Poll(const std::function<bool()>& predicate, std::chrono::milliseconds budget)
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
                return false;
            }
            std::this_thread::sleep_for(kPollSlice);
        }
    }

} // namespace

// Graph query semantics (docs/design/astra_rmw_cyclonedds_cpp.md §1.4 and §4.3 (e)).
//
// History, so the flip is not mistaken for a regression: this case used to be named
// ReportsOnlyTopicsThisParticipantCreated and asserted the opposite — that a second participant of
// the same backend sees an **empty** list, because the view was the participant's own registration
// table. That limitation (D11) is gone: GetTopicNamesAndTypes() reads the DDS builtin topics, so
// the view is the graph of the domain. The assertion is inverted below.
TEST(DiscoverySemantics, ReportsTheGraphOfTheDomainAcrossParticipants)
{
    CycloneBackend backend;
    BackendOptions options;
    options.domain = kTestDomain;
    ASSERT_TRUE(backend.Init(options));

    std::unique_ptr<Participant> first;
    std::unique_ptr<Participant> second;
    ASSERT_TRUE(backend.CreateParticipant(&first));
    ASSERT_TRUE(backend.CreateParticipant(&second));
    ASSERT_NE(nullptr, first.get());
    ASSERT_NE(nullptr, second.get());

    std::unique_ptr<Publisher> publisher;
    std::unique_ptr<Subscription> subscription;
    ASSERT_TRUE(first->CreatePublisher(kStateTopic, kStateType, kStateHash, Qos{}, &publisher));
    ASSERT_TRUE(first->CreateSubscription(kCommandTopic, kCommandType, kCommandHash, Qos{}, 4, &subscription));

    // The participant that created the topics sees them, with the business identity its endpoints
    // published (the DDS type of every endpoint is the envelope type, so the identity has to come
    // from the endpoint USER_DATA rather than from the DDS type name).
    std::vector<TopicNameAndType> topics;
    topics.push_back(TopicNameAndType{"stale", "stale", "stale"});
    ASSERT_TRUE(Poll(
        [&first, &topics]()
        {
            return first->GetTopicNamesAndTypes(&topics) && Find(topics, kStateTopic) != nullptr &&
                   Find(topics, kCommandTopic) != nullptr;
        },
        kGraphBudget))
        << "the graph does not report the topics of this participant";

    const TopicNameAndType* state = Find(topics, kStateTopic);
    ASSERT_NE(nullptr, state) << "the topic of this participant is missing from the view";
    EXPECT_EQ(std::string(kStateType), state->type_name);
    EXPECT_EQ(std::string(kStateHash), state->schema_hash);

    const TopicNameAndType* command = Find(topics, kCommandTopic);
    ASSERT_NE(nullptr, command);
    EXPECT_EQ(std::string(kCommandType), command->type_name);
    EXPECT_EQ(std::string(kCommandHash), command->schema_hash);

    // A second participant of the same domain sees the same topics — this is the assertion that
    // used to be inverted. It only has a participant, no entity of its own.
    std::vector<TopicNameAndType> other;
    ASSERT_TRUE(Poll(
        [&second, &other]()
        {
            return second->GetTopicNamesAndTypes(&other) && Find(other, kStateTopic) != nullptr &&
                   Find(other, kCommandTopic) != nullptr;
        },
        kGraphBudget))
        << "the graph of a second participant does not report the topics of the first";
    const TopicNameAndType* observed = Find(other, kStateTopic);
    ASSERT_NE(nullptr, observed);
    EXPECT_EQ(std::string(kStateType), observed->type_name)
        << "the business type has to cross the participant boundary, not only the topic name";
    EXPECT_EQ(std::string(kStateHash), observed->schema_hash);

    // Endpoint counts and the participant view are part of the same graph.
    EndpointCounts counts;
    ASSERT_TRUE(second->CountEndpoints(kStateTopic, &counts));
    EXPECT_EQ(std::size_t{1}, counts.publishers);
    EXPECT_EQ(std::size_t{0}, counts.subscribers);
    ASSERT_TRUE(second->CountEndpoints(kCommandTopic, &counts));
    EXPECT_EQ(std::size_t{0}, counts.publishers);
    EXPECT_EQ(std::size_t{1}, counts.subscribers);

    std::vector<ParticipantInfo> participants;
    ASSERT_TRUE(second->GetParticipants(&participants));
    EXPECT_GE(participants.size(), std::size_t{2}) << "both participants of this process have to be visible";

    EXPECT_EQ(ErrorCode::kInvalidArgument, first->GetTopicNamesAndTypes(nullptr).code);
    EXPECT_EQ(ErrorCode::kInvalidArgument, second->CountEndpoints("", &counts).code);

    // Reverse order of creation, and the backend goes last: Shutdown() after every
    // participant is gone must still be Ok (docs/design/astra_rmw.md §5.2 case 5).
    subscription.reset();
    publisher.reset();
    first.reset();
    second.reset();
    EXPECT_TRUE(backend.Shutdown());
    EXPECT_TRUE(backend.Shutdown());
}

// One topic, two topics… and none again: the graph follows the endpoints, so a destroyed
// participant leaves no trace (the removal path the contract suite asserts for every backend).
TEST(DiscoverySemantics, ForgetsTopicsOfADestroyedParticipant)
{
    CycloneBackend backend;
    BackendOptions options;
    options.domain = kTestDomain;
    ASSERT_TRUE(backend.Init(options));

    std::unique_ptr<Participant> owner;
    std::unique_ptr<Participant> observer;
    ASSERT_TRUE(backend.CreateParticipant(&owner));
    ASSERT_TRUE(backend.CreateParticipant(&observer));
    ASSERT_NE(nullptr, owner.get());
    ASSERT_NE(nullptr, observer.get());

    std::unique_ptr<Publisher> publisher;
    ASSERT_TRUE(owner->CreatePublisher(kStateTopic, kStateType, kStateHash, Qos{}, &publisher));

    EndpointCounts counts;
    ASSERT_TRUE(Poll(
        [&observer, &counts]()
        {
            return observer->CountEndpoints(kStateTopic, &counts) && counts.publishers == 1;
        },
        kGraphBudget))
        << "the graph never showed the writer of the other participant";

    publisher.reset();
    owner.reset();

    ASSERT_TRUE(Poll(
        [&observer]()
        {
            EndpointCounts after;
            std::vector<TopicNameAndType> topics;
            return observer->CountEndpoints(kStateTopic, &after) && after.publishers == 0 &&
                   observer->GetTopicNamesAndTypes(&topics) && Find(topics, kStateTopic) == nullptr;
        },
        kGraphBudget))
        << "the graph still reports the topic of a destroyed participant after 2 s";

    observer.reset();
    EXPECT_TRUE(backend.Shutdown());
}
