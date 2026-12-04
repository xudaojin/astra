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
// Publisher half of the cross backend interop test.
//
// The same source is linked once against the Cyclone DDS backend and once against
// the Fast DDS backend; which one it is, is decided by the .so it links, not by
// this file.
//
// Usage: cross_backend_publisher [count]
// Environment: ASTRA_TEST_DOMAIN (default 11).
//
// Exit codes: 0 every sample was handed to a matched reader, 1 bad arguments,
// 2 backend/participant setup, 5 no reader matched within the budget.

#include <chrono>
#include <cstdint>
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
#include "cross_backend_payload.hpp"

namespace
{

    using astra::rmw::Backend;
    using astra::rmw::BackendOptions;
    using astra::rmw::Participant;
    using astra::rmw::Publisher;
    using astra::rmw::Qos;
    using astra::rmw::Result;
    using astra::rmw::SerializedMessage;

    /// VOLATILE does not promise a sample written before a reader matched, so the
    /// publisher waits for its first match before writing anything
    /// (docs/design §6.4 h; the Cyclone cross process test lost the first sample
    /// without this wait).
    constexpr std::chrono::seconds kMatchBudget(10);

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
    options.domain = astra::rmw::fastrtps::test::TestDomain();
    options.log_sink.log = &astra::rmw::fastrtps::test::LogToStderr;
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
    const Result published =
        participant->CreatePublisher(astra::rmw::fastrtps::test::kTopic, astra::rmw::fastrtps::test::kTypeName,
                                     astra::rmw::fastrtps::test::kSchemaHash, Qos{}, &publisher);
    if (!published || publisher == nullptr)
    {
        std::fprintf(stderr, "publisher: CreatePublisher failed: %s: %s\n", published.code_name(),
                     published.message.c_str());
        return 2;
    }

    const auto deadline = std::chrono::steady_clock::now() + kMatchBudget;
    while (publisher->MatchedSubscriptions() == 0)
    {
        if (std::chrono::steady_clock::now() >= deadline)
        {
            std::fprintf(stderr, "publisher: no subscriber matched within %lld s on domain %s\n",
                         static_cast<long long>(kMatchBudget.count()), options.domain.c_str());
            return 5;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }

    std::printf("MATCHED %zu\n", publisher->MatchedSubscriptions());
    std::fflush(stdout);

    // The local match counter is the middleware's view of a discovered reader, not
    // a guarantee that the peer's history is ready: with VOLATILE a sample written
    // into that window is dropped by the receiver. The publisher therefore sends
    // several full passes of the same logical sample set (same envelope sequence
    // numbers) over a few seconds; the subscriber ignores the duplicates, so the
    // run does not depend on a single fixed settle delay being long enough.
    for (int round = 0; round < 6; ++round)
    {
        for (int sequence = 0; sequence < count; ++sequence)
        {
            SerializedMessage message;
            message.type_name = astra::rmw::fastrtps::test::kTypeName;
            message.schema_hash = astra::rmw::fastrtps::test::kSchemaHash;
            message.payload = astra::rmw::fastrtps::test::MakePayload(sequence);
            message.sequence_number = sequence;
            message.stamp_sec = astra::rmw::fastrtps::test::kStampBaseSec + sequence;
            message.stamp_nanosec = astra::rmw::fastrtps::test::kStampNanosec;
            const Result written = publisher->Publish(message);
            if (!written)
            {
                std::fprintf(stderr, "publisher: Publish(%d) failed: %s: %s\n", sequence, written.code_name(),
                             written.message.c_str());
                return 3;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }
    std::printf("PUBLISHED %d\n", count);
    std::fflush(stdout);

    // DataWriter::write() hands the sample to the RTPS send path and returns; the
    // actual transmission happens on the middleware send thread. Destroying the
    // participant immediately would stop that thread with the samples still queued,
    // so the publisher holds the participant open for one bounded drain period.
    std::this_thread::sleep_for(std::chrono::milliseconds(800));

    publisher.reset();
    participant.reset();
    if (!backend->Shutdown())
    {
        std::fprintf(stderr, "publisher: Shutdown failed\n");
        return 2;
    }
    return 0;
}