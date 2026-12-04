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
// Subscriber half of the cross process end to end test.
//
// Usage: cross_process_subscriber [count]
// Environment: ASTRA_TEST_DOMAIN (default 73).
//
// Exit codes: 0 every expected sample arrived and validated, 1 bad arguments,
// 2 backend/participant setup, 5 wait failed, 6 take failed, 7 a payload or
// envelope identity check failed, 8 timeout with samples missing.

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
#include "cross_process_payload.hpp"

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
    constexpr std::chrono::seconds kReceiveBudget(15);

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
    options.domain = astra::rmw::cyclonedds::test::TestDomain();
    options.log_sink.log = &astra::rmw::cyclonedds::test::LogToStderr;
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
        participant->CreateSubscription(astra::rmw::cyclonedds::test::kTopic, astra::rmw::cyclonedds::test::kTypeName,
                                        astra::rmw::cyclonedds::test::kSchemaHash, Qos{}, 16, &subscription);
    if (!subscribed || subscription == nullptr)
    {
        std::fprintf(stderr, "subscriber: CreateSubscription failed: %s: %s\n", subscribed.code_name(),
                     subscribed.message.c_str());
        return 2;
    }

    std::unique_ptr<WaitSet> wait_set;
    const Result wait_set_created = participant->CreateWaitSet(&wait_set);
    if (!wait_set_created || wait_set == nullptr)
    {
        std::fprintf(stderr, "subscriber: CreateWaitSet failed: %s: %s\n", wait_set_created.code_name(),
                     wait_set_created.message.c_str());
        return 2;
    }
    const Result added = wait_set->AddSubscription(subscription.get());
    if (!added)
    {
        std::fprintf(stderr, "subscriber: AddSubscription failed: %s: %s\n", added.code_name(), added.message.c_str());
        return 2;
    }

    std::vector<bool> seen(static_cast<std::size_t>(count), false);
    std::size_t received = 0;
    const auto deadline = std::chrono::steady_clock::now() + kReceiveBudget;

    while (received < static_cast<std::size_t>(count) && std::chrono::steady_clock::now() < deadline)
    {
        std::size_t ready = 0;
        const Result waited = wait_set->Wait(kWaitSliceNs, &ready);
        if (!waited && waited.code != ErrorCode::kTimeout)
        {
            std::fprintf(stderr, "subscriber: Wait failed: %s: %s\n", waited.code_name(), waited.message.c_str());
            return 5;
        }

        for (;;)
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
                break;
            }
            if (message.type_name != astra::rmw::cyclonedds::test::kTypeName ||
                message.schema_hash != astra::rmw::cyclonedds::test::kSchemaHash)
            {
                std::fprintf(stderr, "subscriber: envelope identity mismatch: type_name '%s' schema '%s'\n",
                             message.type_name.c_str(), message.schema_hash.c_str());
                return 7;
            }
            const std::int64_t sequence = message.sequence_number;
            if (sequence < 0 || sequence >= count)
            {
                std::fprintf(stderr, "subscriber: sequence %lld is outside [0, %d)\n", static_cast<long long>(sequence),
                             count);
                return 7;
            }
            if (!astra::rmw::cyclonedds::test::PayloadMatches(message.payload, sequence))
            {
                std::fprintf(stderr, "subscriber: payload of sequence %lld (%zu bytes) does not match\n",
                             static_cast<long long>(sequence), message.payload.size());
                return 7;
            }
            const std::int64_t expected_sec = astra::rmw::cyclonedds::test::kStampBaseSec + sequence;
            const std::uint32_t expected_nanosec = 1000U + static_cast<std::uint32_t>(sequence);
            if (message.stamp_sec != expected_sec || message.stamp_nanosec != expected_nanosec)
            {
                std::fprintf(stderr, "subscriber: stamp of sequence %lld was %lld.%u, expected %lld.%u\n",
                             static_cast<long long>(sequence), static_cast<long long>(message.stamp_sec),
                             message.stamp_nanosec, static_cast<long long>(expected_sec), expected_nanosec);
                return 7;
            }
            if (!seen[static_cast<std::size_t>(sequence)])
            {
                seen[static_cast<std::size_t>(sequence)] = true;
                ++received;
            }
            std::printf("subscriber: received sequence %lld (%zu bytes)\n", static_cast<long long>(sequence),
                        message.payload.size());
            std::fflush(stdout);
        }
    }

    if (received != static_cast<std::size_t>(count))
    {
        std::fprintf(stderr, "subscriber: only %zu of %d samples arrived; missing:", received, count);
        for (int index = 0; index < count; ++index)
        {
            if (!seen[static_cast<std::size_t>(index)])
            {
                std::fprintf(stderr, " %d", index);
            }
        }
        std::fprintf(stderr, "\n");
        return 8;
    }

    std::printf("subscriber: received all %d samples on domain %s\n", count, options.domain.c_str());
    wait_set.reset();
    subscription.reset();
    participant.reset();
    const Result shutdown = backend->Shutdown();
    if (!shutdown)
    {
        std::fprintf(stderr, "subscriber: Shutdown failed: %s: %s\n", shutdown.code_name(), shutdown.message.c_str());
        return 2;
    }
    return 0;
}
