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
// Subscriber half of a typed topic run across a process boundary
// (docs/design/astra_rmw_fastrtps_cpp.md "typed topic").
//
// Reads the XCDR1 bytes the backend delivers with astra::typesupport::TypeSupport<T>, i.e.
// exactly what the publisher encoded, and compares every member of every sample. Prints
// READY as soon as the reader exists, so the run script waits for a fact instead of a sleep.
//
// Usage: cross_process_typed_subscriber [count]
// Environment: ASTRA_TEST_DOMAIN (default 96).
//
// Exit codes: 0 all samples validated (prints "SUBSCRIBER OK <n>"), 1 bad arguments,
// 2 backend/participant setup, 4 a sample failed to decode or compare, 5 nothing arrived
// within the budget.

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <vector>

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
#include "astra/rmw/qos.hpp"
#include "astra/rmw/subscription.hpp"
#include "astra/rmw/types.hpp"
#include "astra/typesupport/idl_type_support.hpp"
#include "typed_topic_sample.hpp"

namespace
{

    using astra::rmw::BackendOptions;
    using astra::rmw::Participant;
    using astra::rmw::Qos;
    using astra::rmw::Result;
    using astra::rmw::SerializedMessage;
    using astra::rmw::Subscription;
    using astra::rmw::fastrtps::test::kTypedSampleCount;
    using astra::rmw::fastrtps::test::kTypedTopic;
    using astra::rmw::fastrtps::test::kTypedTypeName;
    using astra::rmw::fastrtps::test::LogToStderr;
    using astra::rmw::fastrtps::test::TypedMismatches;
    using astra::rmw::fastrtps::test::TypedTestDomain;

    using Sample = astra::rmw::fastrtps::test::TypedSampleType;

    constexpr std::chrono::seconds kReceiveBudget(30);

} // namespace

int main(int argc, char** argv)
{
    const int count = argc > 1 ? std::atoi(argv[1]) : kTypedSampleCount;
    if (count <= 0)
    {
        std::fprintf(stderr, "subscriber: the sample count must be positive\n");
        return 1;
    }

    TypedBackend backend;
    BackendOptions options;
    options.domain = TypedTestDomain();
    options.log_sink.log = &LogToStderr;
    const Result initialized = backend.Init(options);
    if (!initialized)
    {
        std::fprintf(stderr, "subscriber: Init failed: %s: %s\n", initialized.code_name(),
                     initialized.message.c_str());
        return 2;
    }

    std::unique_ptr<Participant> participant;
    const Result created = backend.CreateParticipant(&participant);
    if (!created || participant == nullptr)
    {
        std::fprintf(stderr, "subscriber: CreateParticipant failed: %s: %s\n", created.code_name(),
                     created.message.c_str());
        return 2;
    }

    auto* typed = dynamic_cast<typed_backend::TypedParticipant*>(participant.get());
    if (typed == nullptr)
    {
        std::fprintf(stderr, "subscriber: the participant has no typed topic entry point\n");
        return 2;
    }

    const astra::typesupport::TypeSupport<Sample> support;
    const typed_backend::DdsType type = typed_backend::MakeDdsType(support);
    if (type.type_name != kTypedTypeName)
    {
        std::fprintf(stderr, "subscriber: MakeDdsType named '%s', expected '%s'\n", type.type_name.c_str(),
                     kTypedTypeName);
        return 2;
    }

    Qos qos;
    qos.reliability = astra::rmw::Reliability::kReliable;
    qos.depth = 10;

    std::unique_ptr<Subscription> subscription;
    const Result subscribed = typed->CreateTypedSubscription(kTypedTopic, type, qos, 10, &subscription);
    if (!subscribed || subscription == nullptr)
    {
        std::fprintf(stderr, "subscriber: CreateTypedSubscription failed: %s: %s\n", subscribed.code_name(),
                     subscribed.message.c_str());
        return 2;
    }
    std::printf("READY (%s)\n", kBackendName);
    std::fflush(stdout);

    std::set<int> received_sequences;
    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + kReceiveBudget;
    while (static_cast<int>(received_sequences.size()) < count && std::chrono::steady_clock::now() < deadline)
    {
        SerializedMessage message;
        bool taken = false;
        bool has_more = false;
        const Result result = subscription->Take(&message, &taken, &has_more);
        if (!result)
        {
            std::fprintf(stderr, "subscriber: Take failed: %s: %s\n", result.code_name(), result.message.c_str());
            return 2;
        }
        if (!taken)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            continue;
        }
        if (message.type_name != kTypedTypeName)
        {
            std::fprintf(stderr, "subscriber: a sample named type '%s', expected '%s'\n", message.type_name.c_str(),
                         kTypedTypeName);
            return 4;
        }

        Sample decoded;
        if (!support.Deserialize(message.payload.data(), message.payload.size(), &decoded))
        {
            std::fprintf(stderr, "subscriber: %zu bytes did not decode as '%s'\n", message.payload.size(),
                         kTypedTypeName);
            return 4;
        }
        // The sequence number is recoverable from the label, so both fixture shapes can be
        // validated by the same code (the @appendable one also carries an @optional member).
        int sequence = -1;
        if (decoded.label.compare(0, 7, "sample-") == 0)
        {
            sequence = std::atoi(decoded.label.c_str() + 7);
        }
        if (sequence < 0 || sequence >= count)
        {
            std::fprintf(stderr, "subscriber: a sample carries sequence_number %d, outside [0,%d)\n", sequence,
                         count);
            return 4;
        }
        std::string detail;
        if (TypedMismatches(decoded, sequence, &detail) != 0)
        {
            std::fprintf(stderr, "subscriber: sample %d does not match: %s\n", sequence, detail.c_str());
            return 4;
        }
        received_sequences.insert(sequence);
        std::printf("RECEIVED %d (%zu bytes)\n", sequence, message.payload.size());
        std::fflush(stdout);
    }

    if (static_cast<int>(received_sequences.size()) < count)
    {
        std::fprintf(stderr, "subscriber: only %zu of %d samples arrived within %lld s\n", received_sequences.size(),
                     count, static_cast<long long>(kReceiveBudget.count()));
        astra::rmw::fastrtps::test::DumpGraph(participant.get(), kTypedTopic);
        return 5;
    }

    std::printf("SUBSCRIBER OK %d\n", count);
    std::fflush(stdout);

    subscription.reset();
    participant.reset();
    static_cast<void>(backend.Shutdown());
    return 0;
}
