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
// The in-process fast path: the three pieces of evidence of
// docs/design/astra_rclcpp.md §7.2, the structural split of §3.4 (an in-process
// subscription has no DDS reader) and the delivery rules of §5.5.

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "astra/test/rclcpp/v1/gear_report.hpp"
#include "astra/test/rclcpp/v1/vehicle_state.hpp"
#include "rclcpp_test_support.hpp"

namespace
{

    using astra::rclcpp::Context;
    using astra::rclcpp::IntraProcessPolicy;
    using astra::rclcpp::Node;
    using astra::rclcpp::PublisherOptions;
    using astra::rclcpp::QoS;
    using astra::rclcpp::SingleThreadedExecutor;
    using astra::rclcpp::SubscriptionOptions;
    using astra::test::rclcpp::v1::VehicleState;
    using astra_rclcpp_test::CountingTypeSupport;
    using astra_rclcpp_test::MakeCountingTypeSupport;
    using astra_rclcpp_test::OptionsFor;
    using astra_rclcpp_test::PublishUntil;
    using astra_rclcpp_test::SpinFor;
    using astra_rclcpp_test::SpinUntil;

    constexpr std::uint32_t kDomain = 2;

    VehicleState MakeState(double speed)
    {
        VehicleState message;
        message.speed_mps = speed;
        message.frame_id = "map";
        message.stamp_ns = 123456789;
        return message;
    }

    /// The subscription half of the fast path: no DDS reader at all (§3.4).
    SubscriptionOptions IntraProcessOptions()
    {
        SubscriptionOptions options;
        options.use_intra_process = true;
        return options;
    }

    /// The publisher half of the fast path: nothing ever leaves the process.
    PublisherOptions IntraProcessOnlyPublisher(const astra::typesupport::TypeSupportPtr& type_support = nullptr)
    {
        PublisherOptions options;
        options.intra_process = IntraProcessPolicy::kIntraProcessOnly;
        options.type_support = type_support;
        return options;
    }

    /// What a subscription callback saw, by pointer and by value.
    struct Received
    {
        std::mutex mutex;
        std::vector<std::shared_ptr<const VehicleState>> by_pointer;
        std::vector<VehicleState> copies;

        void AddPointer(std::shared_ptr<const VehicleState> message)
        {
            std::lock_guard<std::mutex> lock(mutex);
            by_pointer.push_back(std::move(message));
        }
        void AddCopy(const VehicleState& message)
        {
            std::lock_guard<std::mutex> lock(mutex);
            copies.push_back(message);
        }
        std::size_t Count()
        {
            std::lock_guard<std::mutex> lock(mutex);
            return by_pointer.size() + copies.size();
        }
        std::size_t CountSpeed(double speed)
        {
            std::lock_guard<std::mutex> lock(mutex);
            std::size_t found = 0;
            for (const auto& message : by_pointer)
            {
                if (std::fabs(message->speed_mps - speed) < 1e-9)
                {
                    ++found;
                }
            }
            for (const VehicleState& message : copies)
            {
                if (std::fabs(message.speed_mps - speed) < 1e-9)
                {
                    ++found;
                }
            }
            return found;
        }
        std::vector<std::shared_ptr<const VehicleState>> Pointers()
        {
            std::lock_guard<std::mutex> lock(mutex);
            return by_pointer;
        }
    };

    class IntraProcessTest : public ::testing::Test
    {
    protected:
        static void SetUpTestSuite() { context_ = astra_rclcpp_test::MakeContext(kDomain); }
        static void TearDownTestSuite() { context_.reset(); }

        static Context::SharedPtr context_;
    };

    Context::SharedPtr IntraProcessTest::context_;

    /// G3 evidence 2: the receiver gets the publisher's very object.
    TEST_F(IntraProcessTest, IntraProcessDeliversTheSamePointer)
    {
        auto node = Node::make_shared("same_pointer", "/test", context_);
        // kDefault: the sample is delivered in-process and nothing is written, because
        // no DDS-side subscriber is matched (§5.5).
        auto publisher = node->create_publisher<VehicleState>("/test/same_pointer", QoS(10));

        Received received;
        auto subscription = node->create_subscription<VehicleState>(
            "/test/same_pointer", QoS(10), [&received](std::shared_ptr<const VehicleState> message)
            { received.AddPointer(std::move(message)); }, IntraProcessOptions());

        SingleThreadedExecutor executor(context_);
        executor.add_node(node);

        auto published = std::make_shared<const VehicleState>(MakeState(41.5));
        publisher->publish(published);

        ASSERT_TRUE(SpinUntil(executor, [&received] { return received.Count() == 1; }));
        const std::vector<std::shared_ptr<const VehicleState>> pointers = received.Pointers();
        ASSERT_EQ(pointers.size(), 1U);
        EXPECT_EQ(pointers.front().get(), published.get())
            << "the in-process path must hand over the publisher's own message object";
        EXPECT_GE(pointers.front().use_count(), 2);
        EXPECT_DOUBLE_EQ(pointers.front()->speed_mps, 41.5);
    }

    /// G3 evidence 1: no serialize() at all on the in-process path.
    TEST_F(IntraProcessTest, IntraProcessPathNeverSerializes)
    {
        auto node = Node::make_shared("no_serialize", "/test", context_);
        auto counting = MakeCountingTypeSupport<VehicleState>();
        PublisherOptions publisher_options; // kDefault, and the counting TypeSupportHandle
        publisher_options.type_support = counting;
        auto publisher = node->create_publisher<VehicleState>("/test/no_serialize", QoS(10), publisher_options);

        Received received;
        auto subscription = node->create_subscription<VehicleState>(
            "/test/no_serialize", QoS(10), [&received](std::shared_ptr<const VehicleState> message)
            { received.AddPointer(std::move(message)); }, IntraProcessOptions());

        SingleThreadedExecutor executor(context_);
        executor.add_node(node);

        publisher->publish(std::make_shared<const VehicleState>(MakeState(7.0)));

        ASSERT_TRUE(SpinUntil(executor, [&received] { return received.Count() == 1; }));
        EXPECT_EQ(counting->serialize_calls(), 0) << "an in-process delivery must not serialize the message";
        EXPECT_EQ(counting->deserialize_calls(), 0) << "an in-process delivery must not deserialize the message";
    }

    /// G3 evidence 3: the transport is never asked for bytes on the default policy.
    ///
    /// With nothing matched on the wire and a volatile profile, publish() skips
    /// serialization entirely (§5.5), so the DDS side cannot see the sample — there
    /// is no byte stream at all.
    TEST_F(IntraProcessTest, DdsTransportStaysSilentWithoutDdsSubscribers)
    {
        auto node = Node::make_shared("dds_silent", "/test", context_);
        auto counting = MakeCountingTypeSupport<VehicleState>();
        PublisherOptions publisher_options;
        publisher_options.type_support = counting;
        auto publisher = node->create_publisher<VehicleState>("/test/dds_silent", QoS(10), publisher_options);

        Received intra_received;
        auto intra_subscription = node->create_subscription<VehicleState>(
            "/test/dds_silent", QoS(10), [&intra_received](std::shared_ptr<const VehicleState> message)
            { intra_received.AddPointer(std::move(message)); }, IntraProcessOptions());

        SingleThreadedExecutor executor(context_);
        executor.add_node(node);

        EXPECT_EQ(publisher->matched_subscriptions(), 0U)
            << "the in-process subscriber created no middleware subscription";
        publisher->publish(std::make_shared<const VehicleState>(MakeState(3.0)));
        ASSERT_TRUE(SpinUntil(executor, [&intra_received] { return intra_received.Count() == 1; }));
        SpinFor(executor, std::chrono::milliseconds(300));

        EXPECT_EQ(counting->serialize_calls(), 0)
            << "no DDS-side subscriber and volatile: publish() must not serialize at all";
        EXPECT_EQ(counting->deserialize_calls(), 0);
        EXPECT_EQ(publisher->matched_subscriptions(), 0U);
    }
    /// §3.4 structurally: an in-process subscription has no DDS reader.
    ///
    /// The hard assertion is the getter itself: with only in-process subscribers the
    /// publisher's matched count stays 0, because an in-process subscription creates
    /// no middleware subscription. The second half proves the consequence from the
    /// other side: a publisher of another context that really does write the wire
    /// never reaches this subscription, while a DDS-side subscription in our own
    /// context does receive it.
    TEST_F(IntraProcessTest, IntraSubscriptionCreatesNoRmwSubscription)
    {
        auto node = Node::make_shared("no_reader", "/test", context_);
        auto publisher = node->create_publisher<VehicleState>("/test/no_reader", QoS(10));

        Received received;
        auto subscription = node->create_subscription<VehicleState>(
            "/test/no_reader", QoS(10), [&received](std::shared_ptr<const VehicleState> message)
            { received.AddPointer(std::move(message)); }, IntraProcessOptions());

        SingleThreadedExecutor executor(context_);
        executor.add_node(node);

        EXPECT_EQ(publisher->matched_subscriptions(), 0U)
            << "an in-process subscription must not create a middleware subscription";
        publisher->publish(MakeState(4.0));
        ASSERT_TRUE(SpinUntil(executor, [&received] { return received.Count() == 1; }));
        SpinFor(executor, std::chrono::milliseconds(200));
        EXPECT_EQ(received.Count(), 1U) << "one publish, one callback";
        EXPECT_EQ(publisher->matched_subscriptions(), 0U);

        // A writer of another context, on the same topic, that always writes the wire.
        auto other_context = astra_rclcpp_test::MakeContext(kDomain);
        auto other_node = Node::make_shared("no_reader_other", "/test", other_context);
        auto other_publisher =
            other_node->create_publisher<VehicleState>("/test/no_reader", QoS(10).durability_transient_local());

        // ... and a DDS-side subscription of our own context, which does have a reader.
        Received transport_received;
        auto transport_subscription = node->create_subscription<VehicleState>(
            "/test/no_reader", QoS(10), [&transport_received](std::shared_ptr<const VehicleState> message)
            { transport_received.AddPointer(std::move(message)); });

        const std::size_t intra_before = received.Count();
        ASSERT_TRUE(PublishUntil(other_publisher, executor, MakeState(99.0),
                                 [&transport_received] { return transport_received.Count() > 0; }))
            << "the DDS-side subscription must receive the other context's samples";
        SpinFor(executor, std::chrono::milliseconds(300));
        EXPECT_EQ(received.Count(), intra_before)
            << "an in-process-only subscription has no reader, so another context cannot feed it";
    }
    /// §5.5 rule: a matched in-process subscriber never costs a peer its data.
    TEST_F(IntraProcessTest, IntraProcessAndRemoteSubscriberBothReceiveExactlyOnce)
    {
        auto remote_context = astra_rclcpp_test::MakeContext(kDomain);
        auto local_node = Node::make_shared("both_local", "/test", context_);
        auto remote_node = Node::make_shared("both_remote", "/test", remote_context);

        auto counting = MakeCountingTypeSupport<VehicleState>();
        PublisherOptions publisher_options; // kDefault
        publisher_options.type_support = counting;
        auto publisher = local_node->create_publisher<VehicleState>("/test/both", QoS(10), publisher_options);

        Received local_received;
        auto local_subscription = local_node->create_subscription<VehicleState>(
            "/test/both", QoS(10), [&local_received](std::shared_ptr<const VehicleState> message)
            { local_received.AddPointer(std::move(message)); }, IntraProcessOptions());

        Received remote_received;
        auto remote_subscription = remote_node->create_subscription<VehicleState>(
            "/test/both", QoS(10), [&remote_received](std::shared_ptr<const VehicleState> message)
            { remote_received.AddPointer(std::move(message)); });

        SingleThreadedExecutor local_executor(context_);
        local_executor.add_node(local_node);
        SingleThreadedExecutor remote_executor(remote_context);
        remote_executor.add_node(remote_node);

        // Phase 1: a volatile reader only sees what was published after it matched, so
        // keep publishing until the other participant really has the topic.
        const auto deadline = std::chrono::steady_clock::now() + astra_rclcpp_test::kTransportBudget;
        while (std::chrono::steady_clock::now() < deadline && remote_received.Count() == 0)
        {
            publisher->publish(MakeState(30.0));
            remote_executor.spin_once(std::chrono::milliseconds(20));
            local_executor.spin_once(std::chrono::milliseconds(0));
        }
        ASSERT_GT(remote_received.Count(), 0U) << "the other participant must receive the sample over the transport";
        EXPECT_GT(publisher->matched_subscriptions(), 0U)
            << "the matched count is what told publish() to write the wire";

        // Phase 2: exactly one more publish, delivered on both sides, then a quiet
        // window in which neither side may see another copy of it.
        const double marker = 31.0;
        publisher->publish(MakeState(marker));
        const auto delivered = std::chrono::steady_clock::now() + std::chrono::milliseconds(3000);
        while (std::chrono::steady_clock::now() < delivered && remote_received.CountSpeed(marker) == 0)
        {
            local_executor.spin_once(std::chrono::milliseconds(5));
            remote_executor.spin_once(std::chrono::milliseconds(5));
        }
        const auto quiet_until = std::chrono::steady_clock::now() + std::chrono::milliseconds(300);
        while (std::chrono::steady_clock::now() < quiet_until)
        {
            local_executor.spin_once(std::chrono::milliseconds(5));
            remote_executor.spin_once(std::chrono::milliseconds(5));
        }

        EXPECT_EQ(local_received.CountSpeed(marker), 1U)
            << "the in-process subscriber receives the sample exactly once";
        EXPECT_EQ(remote_received.CountSpeed(marker), 1U) << "the DDS-side subscriber receives the sample exactly once";
        EXPECT_GE(counting->serialize_calls(), 1)
            << "kDefault serializes: a local subscriber never suppresses the wire";
    }

    /// §5.5 rule: transient-local history is never short-circuited, even with no
    /// DDS-side subscriber, because a late joiner is exactly what it is for.
    TEST_F(IntraProcessTest, TransientLocalPublisherStillPublishesWithoutMatchedSubscribers)
    {
        auto node = Node::make_shared("transient", "/test", context_);
        auto counting = MakeCountingTypeSupport<VehicleState>();
        PublisherOptions publisher_options; // kDefault
        publisher_options.type_support = counting;
        auto publisher = node->create_publisher<VehicleState>("/test/transient", QoS(10).durability_transient_local(),
                                                              publisher_options);

        Received received;
        auto subscription = node->create_subscription<VehicleState>(
            "/test/transient", QoS(10).durability_transient_local(),
            [&received](std::shared_ptr<const VehicleState> message) { received.AddPointer(std::move(message)); },
            IntraProcessOptions());

        SingleThreadedExecutor executor(context_);
        executor.add_node(node);

        publisher->publish(std::make_shared<const VehicleState>(MakeState(8.0)));
        ASSERT_TRUE(SpinUntil(executor, [&received] { return received.Count() == 1; }));
        EXPECT_GE(counting->serialize_calls(), 1)
            << "a transient-local publisher must write the transport even when only in-process "
               "subscribers exist";
    }

    /// The default policy under a local subscriber: one publish, one callback.
    TEST_F(IntraProcessTest, NoDuplicateDeliveryOnTheDefaultPath)
    {
        auto node = Node::make_shared("no_duplicate", "/test", context_);
        auto publisher = node->create_publisher<VehicleState>("/test/no_duplicate", QoS(10));

        std::atomic<int> callbacks{0};
        auto subscription = node->create_subscription<VehicleState>(
            "/test/no_duplicate", QoS(10),
            [&callbacks](std::shared_ptr<const VehicleState>) { callbacks.fetch_add(1); }, IntraProcessOptions());

        SingleThreadedExecutor executor(context_);
        executor.add_node(node);

        publisher->publish(std::make_shared<const VehicleState>(MakeState(1.0)));
        ASSERT_TRUE(SpinUntil(executor, [&callbacks] { return callbacks.load() == 1; }));
        SpinFor(executor, std::chrono::milliseconds(300));
        EXPECT_EQ(callbacks.load(), 1);
    }

    /// No in-process subscriber: publish falls back to the transport.
    TEST_F(IntraProcessTest, FallsBackToTransportWithoutAnIntraSubscription)
    {
        auto node = Node::make_shared("fallback", "/test", context_);
        auto counting = MakeCountingTypeSupport<VehicleState>();
        PublisherOptions publisher_options;
        publisher_options.type_support = counting;
        auto publisher = node->create_publisher<VehicleState>("/test/fallback", QoS(10), publisher_options);

        Received received;
        auto subscription = node->create_subscription<VehicleState>(
            "/test/fallback", QoS(10),
            [&received](std::shared_ptr<const VehicleState> message) { received.AddPointer(std::move(message)); });

        SingleThreadedExecutor executor(context_);
        executor.add_node(node);

        ASSERT_TRUE(PublishUntil(publisher, executor, MakeState(11.0), [&received] { return received.Count() > 0; }));
        EXPECT_GE(counting->serialize_calls(), 1) << "the transport path has to serialize";
        const std::vector<std::shared_ptr<const VehicleState>> pointers = received.Pointers();
        ASSERT_FALSE(pointers.empty());
        EXPECT_DOUBLE_EQ(pointers.front()->speed_mps, 11.0);
        EXPECT_EQ(pointers.front()->frame_id, "map");
    }

    /// publish(const T&) copies once into the fast path and delivers the payload.
    TEST_F(IntraProcessTest, PublishingByValueKeepsThePayload)
    {
        auto node = Node::make_shared("by_value", "/test", context_);
        auto counting = MakeCountingTypeSupport<VehicleState>();
        auto publisher =
            node->create_publisher<VehicleState>("/test/by_value", QoS(10), IntraProcessOnlyPublisher(counting));

        std::vector<double> speeds;
        std::mutex mutex;
        auto subscription = node->create_subscription<VehicleState>(
            "/test/by_value", QoS(10),
            [&](const VehicleState& message)
            {
                std::lock_guard<std::mutex> lock(mutex);
                speeds.push_back(message.speed_mps);
            },
            IntraProcessOptions());

        SingleThreadedExecutor executor(context_);
        executor.add_node(node);

        publisher->publish(MakeState(22.5));
        ASSERT_TRUE(SpinUntil(executor,
                              [&]
                              {
                                  std::lock_guard<std::mutex> lock(mutex);
                                  return !speeds.empty();
                              }));
        EXPECT_EQ(speeds.front(), 22.5);
        EXPECT_EQ(counting->serialize_calls(), 0);
    }

    /// A QoS pair the in-process path must refuse stays on the transport, where the
    /// backend — not this layer — decides what matches (§5.4).
    TEST_F(IntraProcessTest, QosIncompatibleSubscriptionDoesNotTakeTheFastPath)
    {
        auto node = Node::make_shared("qos", "/test", context_);
        auto counting = MakeCountingTypeSupport<VehicleState>();
        PublisherOptions publisher_options;
        publisher_options.type_support = counting;
        // Best-effort offered, reliable requested: "offered < requested", the pair the
        // DDS QoS model calls incompatible.
        auto publisher = node->create_publisher<VehicleState>("/test/qos", QoS(10).best_effort(), publisher_options);

        Received intra_received;
        auto intra_subscription = node->create_subscription<VehicleState>(
            "/test/qos", QoS(10).reliable(), [&intra_received](std::shared_ptr<const VehicleState> message)
            { intra_received.AddPointer(std::move(message)); }, IntraProcessOptions());

        // A transport subscriber that the best-effort writer *can* satisfy.
        Received transport_received;
        auto transport_subscription = node->create_subscription<VehicleState>(
            "/test/qos", QoS(10).best_effort(), [&transport_received](std::shared_ptr<const VehicleState> message)
            { transport_received.AddPointer(std::move(message)); });

        SingleThreadedExecutor executor(context_);
        executor.add_node(node);

        ASSERT_TRUE(PublishUntil(publisher, executor, MakeState(5.0),
                                 [&transport_received] { return transport_received.Count() > 0; }));
        SpinFor(executor, std::chrono::milliseconds(300));

        EXPECT_EQ(intra_received.Count(), 0U) << "an incompatible subscription must not be fed by the in-process path";
        EXPECT_GE(counting->serialize_calls(), 1) << "the sample went to the transport, which owns the QoS decision";
    }
    /// The fast path keeps the depth semantics of the QoS: newest depth samples, in
    /// order, and the oldest are dropped.
    TEST_F(IntraProcessTest, QueueDepthAndOrderArePreserved)
    {
        auto node = Node::make_shared("depth", "/test", context_);
        auto publisher = node->create_publisher<VehicleState>("/test/depth", QoS(4), IntraProcessOnlyPublisher());

        std::vector<double> speeds;
        std::mutex mutex;
        auto subscription = node->create_subscription<VehicleState>(
            "/test/depth", QoS(4),
            [&](std::shared_ptr<const VehicleState> message)
            {
                std::lock_guard<std::mutex> lock(mutex);
                speeds.push_back(message->speed_mps);
            },
            IntraProcessOptions());

        SingleThreadedExecutor executor(context_);
        executor.add_node(node);

        for (int index = 0; index < 10; ++index)
        {
            publisher->publish(MakeState(static_cast<double>(index)));
        }
        ASSERT_TRUE(SpinUntil(executor,
                              [&]
                              {
                                  std::lock_guard<std::mutex> lock(mutex);
                                  return speeds.size() >= 4;
                              }));
        SpinFor(executor, std::chrono::milliseconds(100));
        std::lock_guard<std::mutex> lock(mutex);
        ASSERT_EQ(speeds.size(), 4U) << "the mailbox is bounded by the subscription depth";
        EXPECT_DOUBLE_EQ(speeds[0], 6.0);
        EXPECT_DOUBLE_EQ(speeds[1], 7.0);
        EXPECT_DOUBLE_EQ(speeds[2], 8.0);
        EXPECT_DOUBLE_EQ(speeds[3], 9.0);
    }

} // namespace
