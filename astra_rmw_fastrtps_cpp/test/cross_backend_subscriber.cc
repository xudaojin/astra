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
// Subscriber half of the cross backend interop test.
//
// The same source is linked once against the Cyclone DDS backend and once against
// the Fast DDS backend; which one it is, is decided by the .so it links.
//
// Usage: cross_backend_subscriber [count]
// Environment: ASTRA_TEST_DOMAIN (default 11).
//
// Exit codes: 0 every expected sample arrived and validated, 1 bad arguments,
// 2 backend/participant setup, 5 wait failed, 6 take failed, 7 an envelope or
// payload check failed, 8 timeout with samples missing.

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <vector>

#include "astra/rmw/backend.hpp"
#include "astra/rmw/backend_registry.hpp"
#include "astra/rmw/participant.hpp"
#include "astra/rmw/qos.hpp"
#include "astra/rmw/subscription.hpp"
#include "astra/rmw/types.hpp"
#include "astra/rmw/wait_set.hpp"
#include "cross_backend_payload.hpp"

namespace
{

    using astra::rmw::Backend;
    using astra::rmw::BackendOptions;
    using astra::rmw::ErrorCode;
    using astra::rmw::Participant;
    using astra::rmw::Qos;
    using astra::rmw::Result;
    using astra::rmw::SerializedMessage;
    using astra::rmw::Subscription;
    using astra::rmw::WaitSet;

    /// One wait slice; the total budget below covers a cold DDS discovery.
    constexpr std::int64_t kWaitSliceNs = 100LL * 1000 * 1000;
    constexpr std::chrono::seconds kReceiveBudget(20);

} // namespace

int main(int argc, char** argv)
{
    const int count = argc > 1 ? std::atoi(argv[1]) : 5;
    if (count <= 0)
    {
        std::fprintf(stderr, "subscriber: the sample count must be positive\n");
        return 1;
    }

    std::unique_ptr<Backend> backend(astra::rmw::astra_rmw_backend_create());
    if (backend == nullptr)
    {
        std::fprintf(stderr, "subscriber: astra_rmw_backend_create() returned null\n");
        return 2;
    }

    BackendOptions options;
    options.domain = astra::rmw::fastrtps::test::TestDomain();
    options.log_sink.log = &astra::rmw::fastrtps::test::LogToStderr;
    const Result initialized = backend->Init(options);
    if (!initialized)
    {
        std::fprintf(stderr, "subscriber: Init failed: %s: %s\n", initialized.code_name(), initialized.message.c_str());
        return 2;
    }

    std::unique_ptr<Participant> participant;
    const Result created = backend->CreateParticipant(&participant);
    if (!created || participant == nullptr)
    {
        std::fprintf(stderr, "subscriber: CreateParticipant failed: %s: %s\n", created.code_name(),
                     created.message.c_str());
        return 2;
    }

    std::unique_ptr<Subscription> subscription;
    const Result subscribed =
        participant->CreateSubscription(astra::rmw::fastrtps::test::kTopic, astra::rmw::fastrtps::test::kTypeName,
                                        astra::rmw::fastrtps::test::kSchemaHash, Qos{}, 32, &subscription);
    if (!subscribed || subscription == nullptr)
    {
        std::fprintf(stderr, "subscriber: CreateSubscription failed: %s: %s\n", subscribed.code_name(),
                     subscribed.message.c_str());
        return 2;
    }

    std::unique_ptr<WaitSet> wait_set;
    if (!participant->CreateWaitSet(&wait_set) || wait_set == nullptr || !wait_set->AddSubscription(subscription.get()))
    {
        std::fprintf(stderr, "subscriber: the wait set could not be set up\n");
        return 2;
    }

    // The publisher waits for this line before it starts: "ready" must mean the
    // reader exists, not that the process started.
    std::printf("READY\n");
    std::fflush(stdout);

    const auto deadline = std::chrono::steady_clock::now() + kReceiveBudget;
    // The publisher sends several passes of the same sample set because VOLATILE
    // drops what was written before this reader was fully ready; a duplicate is
    // therefore expected and ignored, and every distinct sequence number must be
    // validated exactly once.
    std::vector<bool> seen(static_cast<std::size_t>(count), false);
    int received = 0;
    while (received < count)
    {
        SerializedMessage message;
        bool taken = false;
        bool has_more = false;
        const Result result = subscription->Take(&message, &taken, &has_more);
        if (!result)
        {
            std::fprintf(stderr, "subscriber: Take failed: %s: %s\n", result.code_name(), result.message.c_str());
            return 6;
        }
        if (!taken)
        {
            if (std::chrono::steady_clock::now() >= deadline)
            {
                std::fprintf(stderr, "subscriber: timed out after %d of %d samples\n", received, count);
                return 8;
            }
            std::size_t ready = 0;
            const Result waited = wait_set->Wait(kWaitSliceNs, &ready);
            if (!waited && waited.code != ErrorCode::kTimeout)
            {
                std::fprintf(stderr, "subscriber: Wait failed: %s: %s\n", waited.code_name(), waited.message.c_str());
                return 5;
            }
            continue;
        }

        const std::int64_t sequence = message.sequence_number;
        if (message.type_name != astra::rmw::fastrtps::test::kTypeName)
        {
            std::fprintf(stderr, "subscriber: type_name '%s' != '%s'\n", message.type_name.c_str(),
                         astra::rmw::fastrtps::test::kTypeName);
            return 7;
        }
        if (message.schema_hash != astra::rmw::fastrtps::test::kSchemaHash)
        {
            std::fprintf(stderr, "subscriber: schema_hash '%s' != '%s'\n", message.schema_hash.c_str(),
                         astra::rmw::fastrtps::test::kSchemaHash);
            return 7;
        }
        if (sequence < 0 || sequence >= count)
        {
            std::fprintf(stderr, "subscriber: sequence_number %lld is outside the expected range\n",
                         static_cast<long long>(sequence));
            return 7;
        }
        if (seen[static_cast<std::size_t>(sequence)])
        {
            continue; // a repeated pass of the publisher, already validated
        }
        if (!astra::rmw::fastrtps::test::PayloadMatches(message.payload, sequence))
        {
            std::fprintf(stderr, "subscriber: payload of sample %lld does not match\n",
                         static_cast<long long>(sequence));
            return 7;
        }
        if (message.stamp_sec != astra::rmw::fastrtps::test::kStampBaseSec + sequence ||
            message.stamp_nanosec != astra::rmw::fastrtps::test::kStampNanosec)
        {
            std::fprintf(stderr, "subscriber: stamp of sample %lld is %lld.%u, expected %lld.%u\n",
                         static_cast<long long>(sequence), static_cast<long long>(message.stamp_sec),
                         message.stamp_nanosec,
                         static_cast<long long>(astra::rmw::fastrtps::test::kStampBaseSec + sequence),
                         astra::rmw::fastrtps::test::kStampNanosec);
            return 7;
        }

        seen[static_cast<std::size_t>(sequence)] = true;
        std::printf("RECEIVED seq=%lld has_more=%d\n", static_cast<long long>(sequence), has_more ? 1 : 0);
        std::fflush(stdout);
        ++received;
    }

    std::printf("SUBSCRIBER OK %d\n", received);
    std::fflush(stdout);

    subscription.reset();
    wait_set.reset();
    participant.reset();
    if (!backend->Shutdown())
    {
        std::fprintf(stderr, "subscriber: Shutdown failed\n");
        return 2;
    }
    return 0;
}