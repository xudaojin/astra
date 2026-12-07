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
// Publisher half of a typed topic run across a process boundary.
//
// The same source is compiled twice: once against the Fast DDS backend (the cross process
// typed test of this module) and once against the Cyclone backend, which is what makes the
// cross backend typed interop test (docs/design/astra_rmw_fastrtps_cpp.md "typed topic")
// possible: the bytes are produced by astra::typesupport::TypeSupport<T> on both sides and
// travel as a real DDS type, so only the middleware differs.
//
// Usage: cross_process_typed_publisher [count]
// Environment: ASTRA_TEST_DOMAIN (default 96).
//
// Exit codes: 0 every sample was handed to a matched reader, 1 bad arguments,
// 2 backend/participant setup, 3 a publish failed, 5 no reader matched within the budget.

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>

#if defined(ASTRA_TYPED_TEST_CYCLONE)
#include "astra/rmw_cyclonedds/detail/backend.hpp"
#include "astra/rmw_cyclonedds/detail/typed_topic.hpp"
namespace typed_backend = astra::rmw::cyclonedds;
using TypedBackend = astra::rmw::cyclonedds::CycloneBackend;
inline constexpr char kBackendName[] = "cyclone";
#else
#include "astra/rmw_fastrtps/detail/backend.hpp"
#include "astra/rmw_fastrtps/detail/schema_topic_data_type.hpp"
namespace typed_backend = astra::rmw::fastrtps;
using TypedBackend = astra::rmw::fastrtps::FastddsBackend;
inline constexpr char kBackendName[] = "fastdds";
#endif

#include "astra/rmw/backend.hpp"
#include "astra/rmw/participant.hpp"
#include "astra/rmw/publisher.hpp"
#include "astra/rmw/qos.hpp"
#include "astra/rmw/types.hpp"
#include "astra/typesupport/idl_type_support.hpp"
#include "typed_topic_sample.hpp"

namespace
{

    using astra::rmw::BackendOptions;
    using astra::rmw::Participant;
    using astra::rmw::Publisher;
    using astra::rmw::Qos;
    using astra::rmw::Result;
    using astra::rmw::SerializedMessage;
    using astra::rmw::fastrtps::test::kTypedTopic;
    using astra::rmw::fastrtps::test::kTypedTypeName;
    using astra::rmw::fastrtps::test::LogToStderr;
    using astra::rmw::fastrtps::test::MakeTypedSample;
    using astra::rmw::fastrtps::test::TypedTestDomain;

    using Sample = astra::rmw::fastrtps::test::TypedSampleType;

    constexpr std::chrono::seconds kMatchBudget(10);

} // namespace

int main(int argc, char** argv)
{
    const int count = argc > 1 ? std::atoi(argv[1]) : astra::rmw::fastrtps::test::kTypedSampleCount;
    if (count <= 0)
    {
        std::fprintf(stderr, "publisher: the sample count must be positive\n");
        return 1;
    }

    TypedBackend backend;
    BackendOptions options;
    options.domain = TypedTestDomain();
    options.log_sink.log = &LogToStderr;
    const Result initialized = backend.Init(options);
    if (!initialized)
    {
        std::fprintf(stderr, "publisher: Init failed: %s: %s\n", initialized.code_name(),
                     initialized.message.c_str());
        return 2;
    }

    std::unique_ptr<Participant> participant;
    const Result created = backend.CreateParticipant(&participant);
    if (!created || participant == nullptr)
    {
        std::fprintf(stderr, "publisher: CreateParticipant failed: %s: %s\n", created.code_name(),
                     created.message.c_str());
        return 2;
    }

    auto* typed = dynamic_cast<typed_backend::TypedParticipant*>(participant.get());
    if (typed == nullptr)
    {
        std::fprintf(stderr, "publisher: the participant has no typed topic entry point\n");
        return 2;
    }

    // The type support is the switch: it carries the schema table, so it names a real DDS
    // type and the topic below is created with that type (docs/03-decisions.md D18/D21).
    const astra::typesupport::TypeSupport<Sample> support;
    const typed_backend::DdsType type = typed_backend::MakeDdsType(support);
    if (type.type_name != kTypedTypeName)
    {
        std::fprintf(stderr, "publisher: MakeDdsType named '%s', expected '%s'\n", type.type_name.c_str(),
                     kTypedTypeName);
        return 2;
    }

    Qos qos;
    qos.reliability = astra::rmw::Reliability::kReliable;
    qos.depth = 10;

    std::unique_ptr<Publisher> publisher;
    const Result published = typed->CreateTypedPublisher(kTypedTopic, type, qos, &publisher);
    if (!published || publisher == nullptr)
    {
        std::fprintf(stderr, "publisher: CreateTypedPublisher failed: %s: %s\n", published.code_name(),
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
            astra::rmw::fastrtps::test::DumpGraph(participant.get(), kTypedTopic);
            return 5;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    std::printf("MATCHED %zu (%s)\n", publisher->MatchedSubscriptions(), kBackendName);
    std::fflush(stdout);

    // VOLATILE does not promise a sample written into the window between "matched" and "the
    // peer history is ready", so the same logical sample set is sent over several passes; the
    // subscriber ignores duplicates.
    for (int round = 0; round < 6; ++round)
    {
        for (int sequence = 0; sequence < count; ++sequence)
        {
            SerializedMessage message;
            message.type_name = kTypedTypeName;
            const Sample sample = MakeTypedSample(sequence);
            if (!support.Serialize(sample, &message.payload))
            {
                std::fprintf(stderr, "publisher: serializing sample %d failed\n", sequence);
                return 3;
            }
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

    // DataWriter::write() hands the sample to the send path and returns; destroying the
    // participant immediately would stop that path with samples still queued.
    std::this_thread::sleep_for(std::chrono::milliseconds(800));

    publisher.reset();
    participant.reset();
    static_cast<void>(backend.Shutdown());
    return 0;
}
