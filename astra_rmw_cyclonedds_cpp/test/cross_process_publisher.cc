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
// Publisher half of the cross process end to end test.
//
// Usage: cross_process_publisher [count]
// Environment: ASTRA_TEST_DOMAIN (default 73).
//
// Exit codes: 0 all samples sent, 1 bad arguments, 2 backend/participant setup,
// 3 no subscriber matched, 4 publish failed, 5 shutdown failed.

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <thread>

#include "astra/rmw/backend.hpp"
#include "astra/rmw/backend_registry.hpp"
#include "astra/rmw/participant.hpp"
#include "astra/rmw/publisher.hpp"
#include "astra/rmw/qos.hpp"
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
    using astra::rmw::SerializedMessage;

    constexpr std::chrono::milliseconds kMatchBudget(10000);
    constexpr std::chrono::milliseconds kPollSlice(20);

} // namespace

int main(int argc, char** argv)
{
    const int count = argc > 1 ? std::atoi(argv[1]) : 5;
    if (count <= 0)
    {
        std::fprintf(stderr, "publisher: the sample count must be positive\n");
        return 1;
    }

    std::unique_ptr<Backend> backend(astra::rmw::astra_rmw_backend_create());
    if (backend == nullptr)
    {
        std::fprintf(stderr, "publisher: astra_rmw_backend_create() returned null\n");
        return 2;
    }

    BackendOptions options;
    options.domain = astra::rmw::cyclonedds::test::TestDomain();
    options.log_sink.log = &astra::rmw::cyclonedds::test::LogToStderr;
    const Result initialized = backend->Init(options);
    if (!initialized)
    {
        std::fprintf(stderr, "publisher: Init failed: %s: %s\n", initialized.code_name(), initialized.message.c_str());
        return 2;
    }

    std::unique_ptr<Participant> participant;
    const Result created = backend->CreateParticipant(&participant);
    if (!created || participant == nullptr)
    {
        std::fprintf(stderr, "publisher: CreateParticipant failed: %s: %s\n", created.code_name(),
                     created.message.c_str());
        return 2;
    }

    std::unique_ptr<Publisher> publisher;
    const Result publisher_created =
        participant->CreatePublisher(astra::rmw::cyclonedds::test::kTopic, astra::rmw::cyclonedds::test::kTypeName,
                                     astra::rmw::cyclonedds::test::kSchemaHash, Qos{}, &publisher);
    if (!publisher_created || publisher == nullptr)
    {
        std::fprintf(stderr, "publisher: CreatePublisher failed: %s: %s\n", publisher_created.code_name(),
                     publisher_created.message.c_str());
        return 2;
    }

    // A VOLATILE reader receives nothing that was written before it matched, so the
    // run starts only after the DDS graph shows the subscriber. This is the correct
    // synchronisation for a cross process case, not a workaround
    // (docs/design/astra_rmw_cyclonedds_cpp.md §7.2).
    const auto deadline = std::chrono::steady_clock::now() + kMatchBudget;
    while (publisher->MatchedSubscriptions() == 0 && std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::sleep_for(kPollSlice);
    }
    if (publisher->MatchedSubscriptions() == 0)
    {
        std::fprintf(stderr, "publisher: no subscriber matched within 10s on domain %s\n", options.domain.c_str());
        return 3;
    }
    std::printf("publisher: subscriber matched on domain %s\n", options.domain.c_str());
    std::fflush(stdout);

    for (int index = 0; index < count; ++index)
    {
        SerializedMessage message;
        message.type_name = astra::rmw::cyclonedds::test::kTypeName;
        message.schema_hash = astra::rmw::cyclonedds::test::kSchemaHash;
        message.payload = astra::rmw::cyclonedds::test::MakePayload(index);
        message.sequence_number = index;
        message.stamp_sec = astra::rmw::cyclonedds::test::kStampBaseSec + index;
        message.stamp_nanosec = 1000U + static_cast<std::uint32_t>(index);

        const Result published = publisher->Publish(message);
        if (!published)
        {
            std::fprintf(stderr, "publisher: Publish(%d) failed: %s: %s\n", index, published.code_name(),
                         published.message.c_str());
            return 4;
        }
        std::printf("publisher: sent sequence %d (%zu bytes)\n", index, message.payload.size());
        std::fflush(stdout);
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }

    publisher.reset();
    participant.reset();
    const Result shutdown = backend->Shutdown();
    if (!shutdown)
    {
        std::fprintf(stderr, "publisher: Shutdown failed: %s: %s\n", shutdown.code_name(), shutdown.message.c_str());
        return 5;
    }

    std::printf("publisher: %d samples sent on domain %s\n", count, options.domain.c_str());
    return 0;
}
