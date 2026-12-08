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
// The module is an optional extension: a node that never constructs a
// ParameterServer keeps sending and receiving, even though the module is linked
// into this executable (docs/design/astra_parameters.md §1.3).

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <string>

#include "astra/rclcpp/rclcpp.hpp"
#include "parameter_dds_support.hpp"
#include "astra/test/parameters/v1/probe.hpp"

namespace
{

    using astra::rclcpp::Node;
    using astra::rclcpp::QoS;
    using astra::rclcpp::SingleThreadedExecutor;
    using astra::rclcpp::SubscriptionOptions;
    using astra::test::parameters::v1::Probe;

    constexpr std::uint32_t kDomain = 9;

    TEST(ParameterOptionality, AnOrdinaryNodeWorksWhileTheModuleIsLinked)
    {
        auto talker_context = astra_parameters_test::MakeContext(kDomain);
        auto listener_context = astra_parameters_test::MakeContext(kDomain);
        auto talker = Node::make_shared("plain_talker", "/plain", talker_context);
        auto listener = Node::make_shared("plain_listener", "/plain", listener_context);

        auto publisher = talker->create_publisher<Probe>("/plain/probe", QoS(10));
        std::atomic<int> received{0};
        SubscriptionOptions options;
        options.use_intra_process = false;
        auto subscription = listener->create_subscription<Probe>(
            "/plain/probe", QoS(10), [&received](std::shared_ptr<const Probe>) { received.fetch_add(1); }, options);
        (void)subscription;

        SingleThreadedExecutor executor(listener_context);
        executor.add_node(listener);

        Probe message;
        message.text = "no parameter server in this process";
        message.sequence_number = 1;
        const auto deadline = std::chrono::steady_clock::now() + astra_parameters_test::kTransportBudget;
        while (std::chrono::steady_clock::now() < deadline && received.load() == 0)
        {
            publisher->publish(message);
            executor.spin_once(std::chrono::milliseconds(20));
        }

        EXPECT_GT(received.load(), 0) << "an ordinary node did not exchange a message";
    }

} // namespace
