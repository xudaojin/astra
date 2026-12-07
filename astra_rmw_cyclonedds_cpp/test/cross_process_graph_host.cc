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
// Host half of the cross process graph query test: it creates one writer and one reader on a
// topic of its own and then stays alive until the run script stops it, so the observer process has
// something to discover.
//
// Usage: cross_process_graph_host
// Environment: ASTRA_TEST_GRAPH_DOMAIN (default 74).
//
// Exit codes: 0 stopped by the run script, 2 backend/participant setup, 3 entity creation.

#include <chrono>
#include <cstdio>
#include <memory>
#include <thread>

#include "astra/rmw/backend.hpp"
#include "astra/rmw/backend_registry.hpp"
#include "astra/rmw/participant.hpp"
#include "astra/rmw/publisher.hpp"
#include "astra/rmw/qos.hpp"
#include "astra/rmw/subscription.hpp"
#include "astra/rmw/types.hpp"
#include "cross_process_payload.hpp"

namespace
{

    using astra::rmw::Backend;
    using astra::rmw::BackendOptions;
    using astra::rmw::Participant;
    using astra::rmw::Publisher;
    using astra::rmw::Qos;
    using astra::rmw::Result;
    using astra::rmw::Subscription;

    /// How long this half waits to be stopped; a run script that dies leaves no orphan behind.
    constexpr std::chrono::milliseconds kLifetime(30000);

} // namespace

int main()
{
    std::unique_ptr<Backend> backend(astra::rmw::astra_rmw_backend_create());
    if (backend == nullptr)
    {
        std::fprintf(stderr, "host: astra_rmw_backend_create() returned null\n");
        return 2;
    }

    BackendOptions options;
    options.domain = astra::rmw::cyclonedds::test::GraphDomain();
    options.log_sink.log = &astra::rmw::cyclonedds::test::LogToStderr;
    const Result initialized = backend->Init(options);
    if (!initialized)
    {
        std::fprintf(stderr, "host: Init failed: %s: %s\n", initialized.code_name(), initialized.message.c_str());
        return 2;
    }

    std::unique_ptr<Participant> participant;
    const Result created = backend->CreateParticipant(&participant);
    if (!created || participant == nullptr)
    {
        std::fprintf(stderr, "host: CreateParticipant failed: %s: %s\n", created.code_name(),
                     created.message.c_str());
        return 2;
    }

    std::unique_ptr<Publisher> publisher;
    std::unique_ptr<Subscription> subscription;
    const Result publisher_created = participant->CreatePublisher(
        astra::rmw::cyclonedds::test::kGraphTopic, astra::rmw::cyclonedds::test::kGraphTypeName,
        astra::rmw::cyclonedds::test::kGraphSchemaHash, Qos{}, &publisher);
    const Result subscription_created = participant->CreateSubscription(
        astra::rmw::cyclonedds::test::kGraphTopic, astra::rmw::cyclonedds::test::kGraphTypeName,
        astra::rmw::cyclonedds::test::kGraphSchemaHash, Qos{}, 4, &subscription);
    if (!publisher_created || !subscription_created || publisher == nullptr || subscription == nullptr)
    {
        std::fprintf(stderr, "host: entity creation failed: %s: %s / %s: %s\n", publisher_created.code_name(),
                     publisher_created.message.c_str(), subscription_created.code_name(),
                     subscription_created.message.c_str());
        return 3;
    }

    // The observer waits for this line instead of sleeping: the run is ordered by the graph, not
    // by a timeout (docs/design/astra_rmw_cyclonedds_cpp.md §7.2).
    std::printf("host: ready: topic %s on domain %s\n", astra::rmw::cyclonedds::test::kGraphTopic,
                options.domain.c_str());
    std::fflush(stdout);

    std::this_thread::sleep_for(kLifetime);

    subscription.reset();
    publisher.reset();
    participant.reset();
    const Result shutdown = backend->Shutdown();
    if (!shutdown)
    {
        std::fprintf(stderr, "host: Shutdown failed: %s: %s\n", shutdown.code_name(), shutdown.message.c_str());
        return 3;
    }
    std::printf("host: stopped after its lifetime\n");
    return 0;
}
