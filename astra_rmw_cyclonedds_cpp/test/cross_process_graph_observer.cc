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
// Observer half of the cross process graph query test: it runs in its own process, creates a
// participant and nothing else, and waits until the DDS graph of the domain shows the topic, its
// endpoints and their business identity — published by the *other* process.
//
// Usage: cross_process_graph_observer
// Environment: ASTRA_TEST_GRAPH_DOMAIN (default 74).
//
// Exit codes: 0 the graph was seen, 2 backend/participant setup, 4 topic never appeared,
// 5 endpoint counts wrong, 6 endpoint identity wrong, 7 participant list wrong.

#include <chrono>
#include <cstdio>
#include <cstddef>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "astra/rmw/backend.hpp"
#include "astra/rmw/backend_registry.hpp"
#include "astra/rmw/participant.hpp"
#include "astra/rmw/qos.hpp"
#include "astra/rmw/types.hpp"
#include "cross_process_payload.hpp"

namespace
{

    using astra::rmw::Backend;
    using astra::rmw::BackendOptions;
    using astra::rmw::EndpointCounts;
    using astra::rmw::EndpointInfo;
    using astra::rmw::Participant;
    using astra::rmw::ParticipantInfo;
    using astra::rmw::Result;
    using astra::rmw::TopicNameAndType;

    constexpr std::chrono::milliseconds kDiscoveryBudget(10000);
    constexpr std::chrono::milliseconds kPollSlice(50);

} // namespace

int main()
{
    std::unique_ptr<Backend> backend(astra::rmw::astra_rmw_backend_create());
    if (backend == nullptr)
    {
        std::fprintf(stderr, "observer: astra_rmw_backend_create() returned null\n");
        return 2;
    }

    BackendOptions options;
    options.domain = astra::rmw::cyclonedds::test::GraphDomain();
    options.log_sink.log = &astra::rmw::cyclonedds::test::LogToStderr;
    const Result initialized = backend->Init(options);
    if (!initialized)
    {
        std::fprintf(stderr, "observer: Init failed: %s: %s\n", initialized.code_name(), initialized.message.c_str());
        return 2;
    }

    std::unique_ptr<Participant> participant;
    const Result created = backend->CreateParticipant(&participant);
    if (!created || participant == nullptr)
    {
        std::fprintf(stderr, "observer: CreateParticipant failed: %s: %s\n", created.code_name(),
                     created.message.c_str());
        return 2;
    }

    // Wait for the graph of the other process: the topic, and both of its endpoints.
    EndpointCounts counts;
    const auto deadline = std::chrono::steady_clock::now() + kDiscoveryBudget;
    bool seen = false;
    while (std::chrono::steady_clock::now() < deadline)
    {
        if (!participant->CountEndpoints(astra::rmw::cyclonedds::test::kGraphTopic, &counts))
        {
            std::fprintf(stderr, "observer: CountEndpoints failed\n");
            return 5;
        }
        if (counts.publishers >= 1 && counts.subscribers >= 1)
        {
            seen = true;
            break;
        }
        std::this_thread::sleep_for(kPollSlice);
    }
    if (!seen)
    {
        std::fprintf(stderr, "observer: the graph of domain %s never showed %s (counts %zu/%zu)\n",
                     options.domain.c_str(), astra::rmw::cyclonedds::test::kGraphTopic, counts.publishers,
                     counts.subscribers);
        return 4;
    }
    std::printf("observer: graph shows %s with %zu publisher(s) and %zu subscriber(s)\n",
                astra::rmw::cyclonedds::test::kGraphTopic, counts.publishers, counts.subscribers);

    std::vector<TopicNameAndType> topics;
    std::vector<EndpointInfo> endpoints;
    if (!participant->GetTopicNamesAndTypes(&topics) ||
        !participant->GetEndpointInfo(astra::rmw::cyclonedds::test::kGraphTopic, &endpoints))
    {
        std::fprintf(stderr, "observer: the graph queries of the topic failed\n");
        return 6;
    }

    std::size_t writers = 0;
    std::size_t readers = 0;
    for (const EndpointInfo& endpoint : endpoints)
    {
        std::printf("observer: endpoint %s %s type '%s' schema '%s'\n", endpoint.guid.c_str(),
                    endpoint.is_publisher ? "writer" : "reader", endpoint.type_name.c_str(),
                    endpoint.schema_hash.c_str());
        (endpoint.is_publisher ? writers : readers) += 1;
        if (endpoint.type_name != astra::rmw::cyclonedds::test::kGraphTypeName ||
            endpoint.schema_hash != astra::rmw::cyclonedds::test::kGraphSchemaHash)
        {
            std::fprintf(stderr, "observer: endpoint %s carries a foreign identity\n", endpoint.guid.c_str());
            return 6;
        }
    }
    if (writers < 1 || readers < 1)
    {
        std::fprintf(stderr, "observer: %zu writer(s) and %zu reader(s) is not the pair the host created\n",
                     writers, readers);
        return 5;
    }

    for (const TopicNameAndType& topic : topics)
    {
        std::printf("observer: topic '%s' type '%s'\n", topic.name.c_str(), topic.type_name.c_str());
    }

    // The participant of the other process is in the same view, so the graph really is domain wide
    // and not a snapshot of this process.
    std::vector<ParticipantInfo> participants;
    if (!participant->GetParticipants(&participants))
    {
        std::fprintf(stderr, "observer: GetParticipants failed\n");
        return 7;
    }
    for (const ParticipantInfo& info : participants)
    {
        std::printf("observer: participant %s\n", info.guid.c_str());
    }
    if (participants.size() < 2)
    {
        std::fprintf(stderr, "observer: the domain view holds %zu participant(s); the host process is missing\n",
                     participants.size());
        return 7;
    }

    participant.reset();
    const Result shutdown = backend->Shutdown();
    if (!shutdown)
    {
        std::fprintf(stderr, "observer: Shutdown failed: %s: %s\n", shutdown.code_name(), shutdown.message.c_str());
        return 2;
    }
    std::printf("observer: cross process graph query OK on domain %s\n", options.domain.c_str());
    return 0;
}
