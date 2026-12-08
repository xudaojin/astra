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
// The node graph heartbeat: what a node says about itself, when it says it, and what it
// must never say (docs/design/astra_rclcpp.md §3.10).

#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <unistd.h>

#include "astra/rcutils/process.hpp"
#include "astra/rclcpp/graph.hpp"
#include "astra/test/rclcpp/v1/gear_report.hpp"
#include "astra/test/rclcpp/v1/vehicle_state.hpp"
#include "rclcpp_test_support.hpp"

namespace
{

    using astra::graph::msg::Endpoint;
    using astra::graph::msg::NodeState;
    using astra::rclcpp::Context;
    using astra::rclcpp::Node;
    using astra::rclcpp::QoS;
    using astra::rclcpp::SingleThreadedExecutor;
    using astra::test::rclcpp::v1::VehicleState;
    using astra_rclcpp_test::MakeContext;
    using astra_rclcpp_test::SpinUntil;

    /// Two domains of the D15 window, both unused by the other suites of this module
    /// (2..6 and 10 are taken): a case of this file must not see, nor be seen by, a probe
    /// that another test executable runs at the same time.
    ///
    /// Only one of them is live at a time. astra_rcl keeps one participant per process, so
    /// every case creates its own context and lets it go before the next one starts -- that
    /// is what makes the `ASTRA_GRAPH_DISCOVERY=0` case a statement about the switch, and
    /// not about whatever else happens to run in that domain.
    constexpr std::uint32_t kEnabledDomain = 8;
    constexpr std::uint32_t kDisabledDomain = 9;

    /// Two periods of the 1 Hz cadence: the heartbeat is published once a second, so two
    /// seconds without a sample means there is no channel.
    constexpr std::chrono::milliseconds kCadenceBudget(2000);

    /// The budget the acceptance criteria give for "an endpoint change shows up".
    constexpr std::chrono::milliseconds kChangeBudget(1500);

    /// Sets ASTRA_GRAPH_DISCOVERY=0 for its lifetime and restores it afterwards, so one
    /// case cannot change what the next one sees.
    class DiscoverySwitch
    {
    public:
        DiscoverySwitch() { ::setenv("ASTRA_GRAPH_DISCOVERY", "0", 1); }

        ~DiscoverySwitch() { ::unsetenv("ASTRA_GRAPH_DISCOVERY"); }

        DiscoverySwitch(const DiscoverySwitch&) = delete;
        DiscoverySwitch& operator=(const DiscoverySwitch&) = delete;
    };

    /// The host name the producer reads, computed the same way (gethostname()).
    std::string HostName()
    {
        char name[256] = {};
        ::gethostname(name, sizeof(name) - 1);
        name[sizeof(name) - 1] = '\0';
        return std::string(name);
    }

    /// A node that only listens on the discovery channel.
    ///
    /// Every probe filters the samples by node name: the listener is a node of its own and
    /// therefore publishes a heartbeat too.
    class Listener
    {
    public:
        Listener(const Context::SharedPtr& context, const std::string& node_name) :
            node_(Node::make_shared(node_name, "/graph", context))
        {
            subscription_ = node_->create_subscription<NodeState>(
                astra::rclcpp::kDiscoveryInfoTopic, QoS(100),
                [this](const NodeState& state)
                {
                    const std::lock_guard<std::mutex> lock(mutex_);
                    samples_.push_back(state);
                });
        }

        const Node::SharedPtr& node() const noexcept { return node_; }

        /// Every sample named @p node_name, oldest first.
        std::vector<NodeState> SamplesOf(const std::string& node_name)
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            std::vector<NodeState> samples;
            for (const NodeState& state : samples_)
            {
                if (state.name == node_name)
                {
                    samples.push_back(state);
                }
            }
            return samples;
        }

        /// How many samples arrived on the channel, whoever sent them.
        std::size_t Count()
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            return samples_.size();
        }

    private:
        Node::SharedPtr node_;
        astra::rclcpp::Subscription<NodeState>::SharedPtr subscription_;
        std::mutex mutex_;
        std::vector<NodeState> samples_;
    };

    /// The node's own description: identity fields, and exactly its own endpoints.
    TEST(Graph, HeartbeatDescribesItsNode)
    {
        auto context = MakeContext(kEnabledDomain);
        auto node = Node::make_shared("graph_node", "/graph", context);
        auto publisher = node->create_publisher<VehicleState>("/graph/state", QoS(10));
        auto subscription =
            node->create_subscription<VehicleState>("/graph/command", QoS(10), [](const VehicleState&) {});
        Listener listener(context, "graph_listener");

        SingleThreadedExecutor executor(context);
        executor.add_node(node);
        executor.add_node(listener.node());

        ASSERT_TRUE(SpinUntil(executor,
                              [&listener]
                              {
                                  const std::vector<NodeState> samples = listener.SamplesOf("graph_node");
                                  return !samples.empty() && samples.back().endpoints.size() == 2;
                              },
                              kCadenceBudget))
            << "no complete heartbeat for graph_node within " << kCadenceBudget.count() << " ms";

        const NodeState state = listener.SamplesOf("graph_node").back();
        EXPECT_TRUE(state.is_alive);
        EXPECT_EQ(state.name, "graph_node");
        EXPECT_EQ(state.namespace_, "/graph");
        EXPECT_EQ(state.host, HostName());
        EXPECT_EQ(state.pid, astra_rcutils_get_pid());
        EXPECT_EQ(state.rmw_implementation, ASTRA_RCL_DEFAULT_BACKEND_NAME);
        EXPECT_EQ(state.domain, std::to_string(kEnabledDomain));
        EXPECT_GT(state.stamp_ns, 0);

        // Exactly this node's endpoints: no discovery publisher of its own, and nothing of
        // the listener. Publishers come first, each in creation order.
        // The IDL type name the graph reports for both endpoints of this node.
        const std::string type_name = astra::rclcpp::type_support_of<VehicleState>()->type_name();
        std::vector<std::string> endpoints;
        for (const Endpoint& endpoint : state.endpoints)
        {
            EXPECT_NE(endpoint.topic, astra::rclcpp::kDiscoveryInfoTopic) << "the channel reported itself";
            endpoints.push_back(std::string(endpoint.is_publisher ? "pub " : "sub ") + endpoint.topic + " " +
                                endpoint.type_name);
        }
        const std::vector<std::string> expected{"pub /graph/state " + type_name,
                                                "sub /graph/command " + type_name};
        EXPECT_EQ(endpoints, expected);

        EXPECT_EQ(astra::rclcpp::GraphTopicName(), std::string(astra::rclcpp::kDiscoveryInfoTopic));
    }

    /// A new endpoint is published on the spot, not only at the next tick.
    TEST(Graph, EndpointChangeIsPublishedWithoutWaitingForTheTick)
    {
        auto context = MakeContext(kEnabledDomain);
        auto node = Node::make_shared("graph_changing_node", "/graph", context);
        auto first = node->create_publisher<VehicleState>("/graph/first", QoS(10));
        Listener listener(context, "graph_listener");

        SingleThreadedExecutor executor(context);
        executor.add_node(node);
        executor.add_node(listener.node());
        ASSERT_TRUE(SpinUntil(executor, [&listener] { return !listener.SamplesOf("graph_changing_node").empty(); },
                              kCadenceBudget))
            << "no heartbeat for graph_changing_node within " << kCadenceBudget.count() << " ms";

        // From here on the node's timer is in no executor, so the cadence cannot produce the
        // next sample: only the immediate publish inside create_publisher() can.
        executor.remove_node(node);
        auto second = node->create_publisher<VehicleState>("/graph/second", QoS(10));

        ASSERT_TRUE(SpinUntil(executor,
                              [&listener]
                              {
                                  const std::vector<NodeState> samples = listener.SamplesOf("graph_changing_node");
                                  return !samples.empty() && samples.back().endpoints.size() == 2;
                              },
                              kChangeBudget))
            << "the new endpoint did not show up within " << kChangeBudget.count() << " ms";
        EXPECT_EQ(listener.SamplesOf("graph_changing_node").back().endpoints[1].topic, "/graph/second");
    }

    /// Going away is announced once, and it is announced before the entities are gone.
    TEST(Graph, ShutdownPublishesTheByeExactlyOnce)
    {
        auto context = MakeContext(kEnabledDomain);
        auto node = Node::make_shared("graph_dying_node", "/graph", context);
        Listener listener(context, "graph_listener");

        SingleThreadedExecutor executor(context);
        executor.add_node(node);
        executor.add_node(listener.node());
        ASSERT_TRUE(SpinUntil(executor, [&listener] { return !listener.SamplesOf("graph_dying_node").empty(); },
                              kCadenceBudget))
            << "no heartbeat for graph_dying_node within " << kCadenceBudget.count() << " ms";

        node->shutdown();
        // The bye left inside shutdown(). The finished node needs no executor any more, and
        // taking it out keeps the probe away from its finished handles.
        executor.remove_node(node);

        ASSERT_TRUE(SpinUntil(executor,
                              [&listener]
                              {
                                  const std::vector<NodeState> samples = listener.SamplesOf("graph_dying_node");
                                  return !samples.empty() && !samples.back().is_alive;
                              },
                              kCadenceBudget))
            << "no is_alive=false sample within " << kCadenceBudget.count() << " ms of Node::shutdown()";

        std::size_t goodbyes = 0;
        for (const NodeState& state : listener.SamplesOf("graph_dying_node"))
        {
            if (!state.is_alive)
            {
                ++goodbyes;
            }
        }
        EXPECT_EQ(goodbyes, 1U) << "the bye is published once, not once per owner of the node";
    }

    /// Dropping the handle is the other way a node goes away, and it says goodbye too.
    TEST(Graph, HandleDestructionPublishesTheBye)
    {
        auto context = MakeContext(kEnabledDomain);
        auto node = Node::make_shared("graph_retiring_node", "/graph", context);
        Listener listener(context, "graph_listener");

        SingleThreadedExecutor executor(context);
        executor.add_node(node);
        executor.add_node(listener.node());
        ASSERT_TRUE(SpinUntil(executor, [&listener] { return !listener.SamplesOf("graph_retiring_node").empty(); },
                              kCadenceBudget))
            << "no heartbeat for graph_retiring_node within " << kCadenceBudget.count() << " ms";

        // The executor holds a reference of its own: taking the node out first makes the reset
        // below the last one, which is what destroys the handle (and sends the bye).
        executor.remove_node(node);
        node.reset();

        ASSERT_TRUE(SpinUntil(executor,
                              [&listener]
                              {
                                  const std::vector<NodeState> samples = listener.SamplesOf("graph_retiring_node");
                                  return !samples.empty() && !samples.back().is_alive;
                              },
                              kCadenceBudget))
            << "no is_alive=false sample within " << kCadenceBudget.count() << " ms of dropping the handle";
    }

    /// ASTRA_GRAPH_DISCOVERY=0 creates no entity on the channel, so nothing is published on
    /// it -- in a domain in which this very process runs the only participant.
    TEST(Graph, DisabledSwitchCreatesNoEntity)
    {
        auto context = MakeContext(kDisabledDomain);
        const DiscoverySwitch disabled;

        auto node = Node::make_shared("graph_disabled_node", "/graph", context);
        auto publisher = node->create_publisher<VehicleState>("/graph/state", QoS(10));
        Listener listener(context, "graph_disabled_listener");

        SingleThreadedExecutor executor(context);
        executor.add_node(node);
        executor.add_node(listener.node());

        // Two cadence periods: a heartbeat would have to arrive. Nothing may.
        static_cast<void>(SpinUntil(executor, [] { return false; }, std::chrono::milliseconds(2200)));
        EXPECT_EQ(listener.Count(), 0U) << "ASTRA_GRAPH_DISCOVERY=0 must create no heartbeat entity";
    }

} // namespace