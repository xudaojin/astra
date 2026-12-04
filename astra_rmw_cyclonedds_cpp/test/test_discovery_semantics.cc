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

#include <memory>
#include <string>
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
    using astra::rmw::ErrorCode;
    using astra::rmw::Participant;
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

} // namespace

// The documented boundary of this backend (docs/design/astra_rmw_cyclonedds_cpp.md
// §1.4): the discovery view is the participant's own registration table, not a DDS
// graph query, because Cyclone DDS 11.0.1 exposes no way to enumerate the graph.
TEST(DiscoverySemantics, ReportsOnlyTopicsThisParticipantCreated)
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

    std::vector<TopicNameAndType> topics;
    topics.push_back(TopicNameAndType{"stale", "stale", "stale"});
    ASSERT_TRUE(first->GetTopicNamesAndTypes(&topics));
    ASSERT_EQ(std::size_t{2}, topics.size()) << "the output must be cleared before it is filled";

    const TopicNameAndType* state = Find(topics, kStateTopic);
    ASSERT_NE(nullptr, state) << "the topic of this participant is missing from the view";
    EXPECT_EQ(std::string(kStateType), state->type_name);
    EXPECT_EQ(std::string(kStateHash), state->schema_hash);

    const TopicNameAndType* command = Find(topics, kCommandTopic);
    ASSERT_NE(nullptr, command);
    EXPECT_EQ(std::string(kCommandType), command->type_name);
    EXPECT_EQ(std::string(kCommandHash), command->schema_hash);

    // A second participant of the same backend does not inherit the first one's
    // registrations: the view is per participant, and no DDS query can widen it.
    std::vector<TopicNameAndType> other;
    ASSERT_TRUE(second->GetTopicNamesAndTypes(&other));
    EXPECT_TRUE(other.empty()) << "the per-participant registry must not leak across participants";

    EXPECT_EQ(ErrorCode::kInvalidArgument, first->GetTopicNamesAndTypes(nullptr).code);

    // Reverse order of creation, and the backend goes last: Shutdown() after every
    // participant is gone must still be Ok (docs/design/astra_rmw.md §5.2 case 5).
    subscription.reset();
    publisher.reset();
    first.reset();
    second.reset();
    EXPECT_TRUE(backend.Shutdown());
    EXPECT_TRUE(backend.Shutdown());
}
