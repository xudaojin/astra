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

#include <dds/dds.h>

#include "astra/rmw/backend.hpp"
#include "astra/rmw/participant.hpp"
#include "astra/rmw/publisher.hpp"
#include "astra/rmw/qos.hpp"
#include "astra/rmw/subscription.hpp"
#include "astra/rmw/types.hpp"
#include "astra/rmw_cyclonedds/detail/backend.hpp"
#include "astra/rmw_cyclonedds/detail/graph_query.hpp"
#include "wire_message.h"

namespace
{

    using astra::rmw::BackendOptions;
    using astra::rmw::EndpointCounts;
    using astra::rmw::EndpointInfo;
    using astra::rmw::ErrorCode;
    using astra::rmw::Participant;
    using astra::rmw::ParticipantInfo;
    using astra::rmw::Publisher;
    using astra::rmw::Qos;
    using astra::rmw::Subscription;
    using astra::rmw::TopicNameAndType;
    using astra::rmw::cyclonedds::CycloneBackend;
    using astra::rmw::cyclonedds::FormatGuid;

    // One domain per case group: the graph is domain wide, so cases must not see each other.
    constexpr char kGraphDomain[] = "81";
    constexpr char kForeignDomain[] = "82";
    constexpr char kStateTopic[] = "/graph/state";
    constexpr char kTypeName[] = "astra.test.cyclonedds.v1.GraphState";
    constexpr char kSchemaHash[] = "0123456789abcdef0123456789abcdef";
    constexpr std::chrono::milliseconds kGraphBudget(2000);
    constexpr std::chrono::milliseconds kPollSlice(20);

    /// Poll @p predicate to a deadline instead of sleeping a fixed amount: discovery on a real
    /// DDS domain is asynchronous.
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

    /// A backend initialized on @p domain, plus a participant.
    struct Fixture
    {
        explicit Fixture(const char* domain)
        {
            BackendOptions options;
            options.domain = domain;
            initialized = backend.Init(options);
            if (initialized)
            {
                created = backend.CreateParticipant(&participant);
            }
        }

        std::unique_ptr<Participant> NewParticipant()
        {
            std::unique_ptr<Participant> created_participant;
            if (!backend.CreateParticipant(&created_participant))
            {
                return nullptr;
            }
            return created_participant;
        }

        CycloneBackend backend;
        std::unique_ptr<Participant> participant;
        astra::rmw::Result initialized = astra::rmw::Result::Ok();
        astra::rmw::Result created = astra::rmw::Result::Ok();
    };

} // namespace

// The reverse of the encoder, as the graph query needs it: the DDS name is what discovery
// carries, the user facing name is what a caller compares against.
TEST(GraphQuery, FormatsADdsGuidAsFourHexGroups)
{
    dds_guid_t guid{};
    for (std::size_t index = 0; index < sizeof(guid.v); ++index)
    {
        guid.v[index] = static_cast<std::uint8_t>(index);
    }
    const std::string text = FormatGuid(guid);
    EXPECT_EQ(35U, text.size());
    EXPECT_EQ("00010203.04050607.08090a0b.0c0d0e0f", text);
}

// The graph of the domain, seen from a second participant of the same process.
TEST(GraphQuery, ReportsTopicsEndpointsAndParticipantsOfTheDomain)
{
    Fixture fixture(kGraphDomain);
    ASSERT_TRUE(fixture.initialized) << fixture.initialized.code_name() << ": " << fixture.initialized.message;
    ASSERT_TRUE(fixture.created) << fixture.created.code_name() << ": " << fixture.created.message;
    std::unique_ptr<Participant> owner = fixture.NewParticipant();
    std::unique_ptr<Participant> observer = fixture.NewParticipant();
    ASSERT_NE(nullptr, owner.get());
    ASSERT_NE(nullptr, observer.get());

    std::unique_ptr<Publisher> publisher;
    std::unique_ptr<Subscription> subscription;
    EXPECT_EQ(ErrorCode::kInvalidArgument, observer->CountEndpoints(kStateTopic, nullptr).code)
        << "the counts output is not optional";
    ASSERT_TRUE(owner->CreatePublisher(kStateTopic, kTypeName, kSchemaHash, Qos{}, &publisher));
    ASSERT_TRUE(owner->CreateSubscription(kStateTopic, kTypeName, kSchemaHash, Qos{}, 4, &subscription));

    EndpointCounts counts;
    ASSERT_TRUE(Poll(
        [&observer, &counts]()
        {
            return observer->CountEndpoints(kStateTopic, &counts) && counts.publishers == 1 &&
                   counts.subscribers == 1;
        },
        kGraphBudget))
        << "the graph did not report the endpoints of another participant within 2 s; last counts: "
        << counts.publishers << "/" << counts.subscribers;

    // The topic itself, with the business identity the endpoints published: on this wire
    // protocol the DDS type name is the envelope type for every topic, so the identity has to
    // come from USER_DATA (docs/design/astra_rmw_cyclonedds_cpp.md §3.5).
    std::vector<TopicNameAndType> topics;
    ASSERT_TRUE(observer->GetTopicNamesAndTypes(&topics));
    const TopicNameAndType* state = Find(topics, kStateTopic);
    ASSERT_NE(nullptr, state) << "the topic of another participant is missing from the graph";
    EXPECT_EQ(std::string(kTypeName), state->type_name);
    EXPECT_EQ(std::string(kSchemaHash), state->schema_hash);

    // Both endpoints, each with its own guid and identity.
    std::vector<EndpointInfo> endpoints;
    ASSERT_TRUE(observer->GetEndpointInfo(kStateTopic, &endpoints));
    ASSERT_EQ(std::size_t{2}, endpoints.size());
    std::size_t writers = 0;
    std::size_t readers = 0;
    for (const EndpointInfo& endpoint : endpoints)
    {
        EXPECT_FALSE(endpoint.guid.empty());
        EXPECT_EQ(std::string(kTypeName), endpoint.type_name);
        EXPECT_EQ(std::string(kSchemaHash), endpoint.schema_hash);
        (endpoint.is_publisher ? writers : readers) += 1;
    }
    EXPECT_EQ(std::size_t{1}, writers);
    EXPECT_EQ(std::size_t{1}, readers);

    // Both participants are in the domain view, the observer itself included.
    std::vector<ParticipantInfo> participants;
    ASSERT_TRUE(observer->GetParticipants(&participants));
    EXPECT_GE(participants.size(), std::size_t{2});
    for (const ParticipantInfo& participant : participants)
    {
        EXPECT_EQ(35U, participant.guid.size()) << "the guid has to be the formatted DDS GUID: " << participant.guid;
    }

    // A topic nobody created is an empty answer, not an error.
    std::vector<EndpointInfo> none;
    ASSERT_TRUE(observer->GetEndpointInfo("/graph/nothing", &none));
    EXPECT_TRUE(none.empty());
    EndpointCounts absent;
    ASSERT_TRUE(observer->CountEndpoints("/graph/nothing", &absent));
    EXPECT_EQ(std::size_t{0}, absent.publishers);
    EXPECT_EQ(std::size_t{0}, absent.subscribers);

    // The graph reports the canonical user facing name, so a lookup does not depend on how the
    // caller spelled the name.
    EndpointCounts canonical;
    ASSERT_TRUE(observer->CountEndpoints("graph/state", &canonical)) << "a name without the leading slash is the same topic";
    EXPECT_EQ(std::size_t{1}, canonical.publishers);
}

// A destroyed participant takes its endpoints, its topic and itself out of the graph.
TEST(GraphQuery, ForgetsDestroyedEndpointsAndParticipants)
{
    Fixture fixture(kGraphDomain);
    ASSERT_TRUE(fixture.initialized) << fixture.initialized.message;
    std::unique_ptr<Participant> owner = fixture.NewParticipant();
    std::unique_ptr<Participant> observer = fixture.NewParticipant();
    ASSERT_NE(nullptr, owner.get());
    ASSERT_NE(nullptr, observer.get());

    std::unique_ptr<Publisher> publisher;
    ASSERT_TRUE(owner->CreatePublisher(kStateTopic, kTypeName, kSchemaHash, Qos{}, &publisher));

    EndpointCounts counts;
    ASSERT_TRUE(Poll(
        [&observer, &counts]()
        {
            return observer->CountEndpoints(kStateTopic, &counts) && counts.publishers == 1;
        },
        kGraphBudget))
        << "the endpoint never appeared";
    std::vector<ParticipantInfo> before;
    ASSERT_TRUE(observer->GetParticipants(&before));
    ASSERT_GE(before.size(), std::size_t{2});

    publisher.reset();
    owner.reset();

    ASSERT_TRUE(Poll(
        [&observer, &before]()
        {
            EndpointCounts after;
            if (!observer->CountEndpoints(kStateTopic, &after))
            {
                return false;
            }
            std::vector<TopicNameAndType> topics;
            if (!observer->GetTopicNamesAndTypes(&topics))
            {
                return false;
            }
            std::vector<ParticipantInfo> participants;
            if (!observer->GetParticipants(&participants))
            {
                return false;
            }
            return after.publishers == 0 && Find(topics, kStateTopic) == nullptr &&
                   participants.size() < before.size();
        },
        kGraphBudget))
        << "the graph still reports the destroyed endpoint, topic or participant after 2 s";
}

// An endpoint of another middleware (or of a hand written DDS writer) publishes no identity:
// the graph then reports the envelope type the DDS discovery data carries, and no schema.
TEST(GraphQuery, FallsBackToTheEnvelopeTypeForAPeerWithoutIdentity)
{
    Fixture fixture(kForeignDomain);
    ASSERT_TRUE(fixture.initialized) << fixture.initialized.message;
    std::unique_ptr<Participant> observer = fixture.NewParticipant();
    ASSERT_NE(nullptr, observer.get());

    // A plain Cyclone DDS writer on the encoded topic name, with default QoS: a peer that knows
    // nothing about the Astra endpoint identity.
    const dds_entity_t raw_participant = dds_create_participant(82, nullptr, nullptr);
    ASSERT_GE(raw_participant, 0);
    const dds_entity_t raw_topic = dds_create_topic(raw_participant, &astra_dds_WireMessage_desc,
                                                    "astra__graph__foreign", nullptr, nullptr);
    ASSERT_GE(raw_topic, 0);
    const dds_entity_t raw_writer = dds_create_writer(raw_participant, raw_topic, nullptr, nullptr);
    ASSERT_GE(raw_writer, 0);

    std::vector<TopicNameAndType> topics;
    ASSERT_TRUE(Poll(
        [&observer, &topics]()
        {
            if (!observer->GetTopicNamesAndTypes(&topics))
            {
                return false;
            }
            return Find(topics, "/graph/foreign") != nullptr;
        },
        kGraphBudget))
        << "the foreign topic never appeared in the graph";

    const TopicNameAndType* foreign = Find(topics, "/graph/foreign");
    ASSERT_NE(nullptr, foreign);
    EXPECT_EQ("astra::dds::WireMessage", foreign->type_name)
        << "without an endpoint identity the only type the graph can name is the envelope type";
    EXPECT_TRUE(foreign->schema_hash.empty());

    std::vector<EndpointInfo> endpoints;
    ASSERT_TRUE(observer->GetEndpointInfo("/graph/foreign", &endpoints));
    ASSERT_EQ(std::size_t{1}, endpoints.size());
    EXPECT_TRUE(endpoints.front().is_publisher);
    EXPECT_TRUE(endpoints.front().type_name.empty())
        << "EndpointInfo reports the business identity, and this peer published none";

    ASSERT_EQ(0, dds_delete(raw_participant));
}

// A burst of graph queries must not read the discovery data once per call: the snapshot is
// reused for kGraphCacheTtl (200 ms).
TEST(GraphQuery, ReusesTheSnapshotWithinTheCacheTtl)
{
    Fixture fixture(kGraphDomain);
    ASSERT_TRUE(fixture.initialized) << fixture.initialized.message;
    std::unique_ptr<Participant> owner = fixture.NewParticipant();
    std::unique_ptr<Participant> observer = fixture.NewParticipant();
    ASSERT_NE(nullptr, owner.get());
    ASSERT_NE(nullptr, observer.get());

    // Prime the cache with an empty graph.
    std::vector<TopicNameAndType> topics;
    ASSERT_TRUE(observer->GetTopicNamesAndTypes(&topics));
    EXPECT_TRUE(Find(topics, "/graph/cached") == nullptr);

    std::unique_ptr<Publisher> publisher;
    ASSERT_TRUE(owner->CreatePublisher("/graph/cached", kTypeName, kSchemaHash, Qos{}, &publisher));

    const auto queried_at = std::chrono::steady_clock::now();
    ASSERT_TRUE(observer->GetTopicNamesAndTypes(&topics));
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - queried_at);
    ASSERT_LT(elapsed, astra::rmw::cyclonedds::kGraphCacheTtl)
        << "the case needs two queries inside the TTL to observe the cache; this machine is too slow";
    EXPECT_TRUE(Find(topics, "/graph/cached") == nullptr)
        << "a snapshot younger than the TTL must be reused, not replaced by a fresh read";

    // After the TTL the graph is read again and the topic shows up.
    ASSERT_TRUE(Poll(
        [&observer, &topics]()
        {
            if (!observer->GetTopicNamesAndTypes(&topics))
            {
                return false;
            }
            return Find(topics, "/graph/cached") != nullptr;
        },
        kGraphBudget))
        << "the graph still hides the topic after the cache TTL";
}

// The graph queries are part of the concurrent surface: a tool thread may query while the
// application keeps creating entities.
TEST(GraphQuery, SurvivesConcurrentQueries)
{
    Fixture fixture(kGraphDomain);
    ASSERT_TRUE(fixture.initialized) << fixture.initialized.message;
    std::unique_ptr<Participant> owner = fixture.NewParticipant();
    std::unique_ptr<Participant> observer = fixture.NewParticipant();
    ASSERT_NE(nullptr, owner.get());
    ASSERT_NE(nullptr, observer.get());

    std::unique_ptr<Publisher> publisher;
    ASSERT_TRUE(owner->CreatePublisher(kStateTopic, kTypeName, kSchemaHash, Qos{}, &publisher));

    std::vector<std::thread> threads;
    std::vector<astra::rmw::Result> results(4);
    for (std::size_t index = 0; index < results.size(); ++index)
    {
        threads.emplace_back(
            [&observer, &results, index]()
            {
                for (int round = 0; round < 50; ++round)
                {
                    std::vector<TopicNameAndType> topics;
                    std::vector<ParticipantInfo> participants;
                    EndpointCounts counts;
                    if (!observer->GetTopicNamesAndTypes(&topics) || !observer->GetParticipants(&participants) ||
                        !observer->CountEndpoints(kStateTopic, &counts))
                    {
                        results[index] = astra::rmw::Result::Error(ErrorCode::kBackendFailure,
                                                                   "a concurrent graph query failed");
                        return;
                    }
                }
            });
    }
    // The writer is created and destroyed while the query threads run.
    for (int round = 0; round < 5; ++round)
    {
        std::unique_ptr<Publisher> extra;
        if (!owner->CreatePublisher("/graph/concurrent", kTypeName, kSchemaHash, Qos{}, &extra))
        {
            ADD_FAILURE() << "CreatePublisher() failed while the graph was queried";
            break;
        }
    }
    for (std::thread& thread : threads)
    {
        thread.join();
    }
    for (const astra::rmw::Result& result : results)
    {
        EXPECT_TRUE(result) << result.message;
    }
}

// Every invalid argument and the destroyed participant path, on all three queries.
TEST(GraphQuery, RejectsInvalidArgumentsAndReportsDestroyedParticipants)
{
    Fixture fixture(kGraphDomain);
    ASSERT_TRUE(fixture.initialized) << fixture.initialized.message;
    std::unique_ptr<Participant> participant = fixture.NewParticipant();
    ASSERT_NE(nullptr, participant.get());

    EndpointCounts counts;
    std::vector<ParticipantInfo> participants;
    std::vector<EndpointInfo> endpoints;
    EXPECT_EQ(ErrorCode::kInvalidArgument, participant->CountEndpoints(kStateTopic, nullptr).code);
    EXPECT_EQ(ErrorCode::kInvalidArgument, participant->CountEndpoints("", &counts).code);
    EXPECT_EQ(ErrorCode::kInvalidArgument, participant->GetParticipants(nullptr).code);
    EXPECT_EQ(ErrorCode::kInvalidArgument, participant->GetEndpointInfo(kStateTopic, nullptr).code);
    EXPECT_EQ(ErrorCode::kInvalidArgument, participant->GetEndpointInfo("", &endpoints).code);
    EXPECT_EQ(ErrorCode::kInvalidArgument, participant->GetTopicNamesAndTypes(nullptr).code);

    // The failure message has to be locatable (docs/00-system-architecture.md §5), and it must
    // carry exactly one module prefix.
    const astra::rmw::Result empty_topic = participant->CountEndpoints("", &counts);
    EXPECT_EQ(0U, empty_topic.message.find("astra_rmw_cyclonedds:"));
    EXPECT_EQ(empty_topic.message.find("astra_rmw_cyclonedds:"),
              empty_topic.message.rfind("astra_rmw_cyclonedds:"))
        << "one module prefix only, not a nested one: " << empty_topic.message;

    // Shutdown releases the DDS participant under the entities, so the queries report
    // kNotInitialized instead of touching a dead graph.
    ASSERT_TRUE(fixture.backend.Shutdown());
    EXPECT_EQ(ErrorCode::kNotInitialized, participant->CountEndpoints(kStateTopic, &counts).code);
    EXPECT_EQ(ErrorCode::kNotInitialized, participant->GetParticipants(&participants).code);
    EXPECT_EQ(ErrorCode::kNotInitialized, participant->GetEndpointInfo(kStateTopic, &endpoints).code);
    std::vector<TopicNameAndType> topics;
    EXPECT_EQ(ErrorCode::kNotInitialized, participant->GetTopicNamesAndTypes(&topics).code);
}
