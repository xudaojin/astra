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

#include <atomic>
#include <chrono>
#include <memory>
#include <thread>

#include "astra/rmw/backend.hpp"
#include "astra/rmw/participant.hpp"
#include "astra/rmw/publisher.hpp"
#include "astra/rmw/qos.hpp"
#include "astra/rmw/subscription.hpp"
#include "astra/rmw/types.hpp"
#include "astra/rmw/wait_set.hpp"
#include "astra/rmw_cyclonedds/detail/backend.hpp"

namespace
{

    using astra::rmw::BackendOptions;
    using astra::rmw::ErrorCode;
    using astra::rmw::Participant;
    using astra::rmw::Publisher;
    using astra::rmw::Qos;
    using astra::rmw::Result;
    using astra::rmw::SerializedMessage;
    using astra::rmw::Subscription;
    using astra::rmw::WaitSet;
    using astra::rmw::cyclonedds::CycloneBackend;

    constexpr char kTestDomain[] = "93";
    constexpr char kTopic[] = "/lifecycle/state";
    constexpr char kTypeName[] = "astra.test.cyclonedds.v1.LifecycleState";
    constexpr char kSchemaHash[] = "0123456789abcdef0123456789abcdef";

    SerializedMessage Sample(std::int64_t sequence)
    {
        SerializedMessage message;
        message.type_name = kTypeName;
        message.schema_hash = kSchemaHash;
        message.payload = {0x01, 0x02, 0x03};
        message.sequence_number = sequence;
        return message;
    }

} // namespace

// docs/design/astra_rmw_cyclonedds_cpp.md §5.2: a thread blocked in Wait() must be
// released with kNotInitialized when the participant is destroyed underneath it,
// not left hanging and not crashed.
TEST(Lifecycle, DestroyingTheParticipantWakesABlockedWait)
{
    CycloneBackend backend;
    BackendOptions options;
    options.domain = kTestDomain;
    ASSERT_TRUE(backend.Init(options));

    std::unique_ptr<Participant> participant;
    ASSERT_TRUE(backend.CreateParticipant(&participant));
    std::unique_ptr<Subscription> subscription;
    ASSERT_TRUE(participant->CreateSubscription(kTopic, kTypeName, kSchemaHash, Qos{}, 4, &subscription));
    std::unique_ptr<WaitSet> wait_set;
    ASSERT_TRUE(participant->CreateWaitSet(&wait_set));
    ASSERT_TRUE(wait_set->AddSubscription(subscription.get()));

    Result wait_result = Result::Ok();
    std::size_t ready = 1234;
    std::thread waiter(
        [&wait_set, &wait_result, &ready]()
        {
            // No timeout: only the destruction of the participant can end this call.
            wait_result = wait_set->Wait(-1, &ready);
        });

    // Give the waiter time to actually block; the assertion below does not depend
    // on this sleep being exact, only on the wait returning at all.
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    participant.reset();
    waiter.join();

    EXPECT_EQ(ErrorCode::kNotInitialized, wait_result.code) << wait_result.code_name() << ": " << wait_result.message;
    EXPECT_FALSE(wait_result.message.empty());
    EXPECT_EQ(std::size_t{0}, ready);

    // The stale objects stay safe to destroy.
    wait_set.reset();
    subscription.reset();
    EXPECT_TRUE(backend.Shutdown());
}

// docs/design/astra_rmw_cyclonedds_cpp.md §5.2: Shutdown() while a producer and a
// consumer keep working must never crash and never invent an error class; the only
// allowed failure is kNotInitialized.
TEST(Lifecycle, ShutdownDuringTrafficStaysSafe)
{
    CycloneBackend backend;
    BackendOptions options;
    options.domain = kTestDomain;
    ASSERT_TRUE(backend.Init(options));

    std::unique_ptr<Participant> participant;
    ASSERT_TRUE(backend.CreateParticipant(&participant));
    std::unique_ptr<Publisher> publisher;
    std::unique_ptr<Subscription> subscription;
    ASSERT_TRUE(participant->CreatePublisher(kTopic, kTypeName, kSchemaHash, Qos{}, &publisher));
    ASSERT_TRUE(participant->CreateSubscription(kTopic, kTypeName, kSchemaHash, Qos{}, 8, &subscription));

    std::atomic<bool> stop{false};
    std::atomic<std::size_t> iterations{0};
    std::atomic<std::size_t> unexpected{0};
    std::thread pump(
        [&publisher, &subscription, &stop, &iterations, &unexpected]()
        {
            while (!stop.load())
            {
                const Result published = publisher->Publish(Sample(iterations.load()));
                if (!published && published.code != ErrorCode::kNotInitialized)
                {
                    ++unexpected;
                }
                SerializedMessage message;
                bool taken = false;
                bool has_more = false;
                const Result taken_result = subscription->Take(&message, &taken, &has_more);
                if (!taken_result && taken_result.code != ErrorCode::kNotInitialized)
                {
                    ++unexpected;
                }
                ++iterations;
            }
        });

    // Let the pump run, then tear the world down underneath it.
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    const Result shutdown = backend.Shutdown();
    stop.store(true);
    pump.join();

    EXPECT_TRUE(shutdown) << shutdown.code_name() << ": " << shutdown.message;
    EXPECT_EQ(std::size_t{0}, unexpected.load()) << "only kNotInitialized may appear after Shutdown()";
    EXPECT_GT(iterations.load(), std::size_t{0});

    publisher.reset();
    subscription.reset();
    participant.reset();
    EXPECT_TRUE(backend.Shutdown());
}

// Backend::Init() after Shutdown() is a fresh epoch: entities of the old epoch stay
// unusable, and a new participant works again (backend.hpp, docs/design/astra_rmw.md
// §4.3).
TEST(Lifecycle, ReinitialisationStartsANewEpoch)
{
    CycloneBackend backend;
    BackendOptions options;
    options.domain = kTestDomain;
    ASSERT_TRUE(backend.Init(options));

    std::unique_ptr<Participant> old_participant;
    ASSERT_TRUE(backend.CreateParticipant(&old_participant));
    std::unique_ptr<Publisher> old_publisher;
    ASSERT_TRUE(old_participant->CreatePublisher(kTopic, kTypeName, kSchemaHash, Qos{}, &old_publisher));

    ASSERT_TRUE(backend.Shutdown());
    EXPECT_FALSE(backend.IsInitialized());
    EXPECT_EQ(ErrorCode::kNotInitialized, old_publisher->Publish(Sample(1)).code);

    ASSERT_TRUE(backend.Init(options));
    EXPECT_TRUE(backend.IsInitialized());

    std::unique_ptr<Participant> participant;
    ASSERT_TRUE(backend.CreateParticipant(&participant));
    std::unique_ptr<Publisher> publisher;
    std::unique_ptr<Subscription> subscription;
    ASSERT_TRUE(participant->CreatePublisher(kTopic, kTypeName, kSchemaHash, Qos{}, &publisher));
    ASSERT_TRUE(participant->CreateSubscription(kTopic, kTypeName, kSchemaHash, Qos{}, 8, &subscription));
    ASSERT_TRUE(publisher->Publish(Sample(2)));

    SerializedMessage received;
    bool taken = false;
    bool has_more = false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!taken && std::chrono::steady_clock::now() < deadline)
    {
        ASSERT_TRUE(subscription->Take(&received, &taken, &has_more));
        if (!taken)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }
    ASSERT_TRUE(taken) << "the new epoch delivered nothing";
    EXPECT_EQ(std::int64_t{2}, received.sequence_number);

    subscription.reset();
    publisher.reset();
    participant.reset();
    old_publisher.reset();
    old_participant.reset();
    EXPECT_TRUE(backend.Shutdown());
}
