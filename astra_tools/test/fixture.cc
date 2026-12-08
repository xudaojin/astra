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
/// The fixture process the astra_tools tests drive (docs/design/astra_tools.md §6).
///
/// One node with one publisher and one subscriber on the same topic, publishing at a
/// fixed rate and stopping cleanly on SIGTERM. It is a real process on purpose: the
/// tests have to prove that `astra topic` and `astra node` observe another process of the
/// domain, not an object inside their own.

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include <unistd.h>

#include "astra/rclcpp/context.hpp"
#include "astra/rclcpp/executor.hpp"
#include "astra/rclcpp/node.hpp"
#include "astra/rclcpp/publisher.hpp"
#include "astra/rclcpp/qos.hpp"
#include "astra/rclcpp/subscription.hpp"
#include "astra/rclcpp/type_support.hpp"
#include "astra/fixture/chatter.hpp"

namespace
{
    std::atomic<bool> g_stop{false};

    void OnSignal(int signal_number)
    {
        static_cast<void>(signal_number);
        g_stop.store(true, std::memory_order_relaxed);
    }

    /// The value of "--name value" in @p argv, or @p fallback.
    std::string Option(int argc, char** argv, const char* name, const std::string& fallback)
    {
        for (int index = 1; index + 1 < argc; ++index)
        {
            if (std::strcmp(argv[index], name) == 0)
            {
                return argv[index + 1];
            }
        }
        return fallback;
    }

    int IntegerOption(int argc, char** argv, const char* name, int fallback)
    {
        const std::string text = Option(argc, argv, name, "");
        if (text.empty())
        {
            return fallback;
        }
        return std::atoi(text.c_str());
    }

} // namespace

int main(int argc, char** argv)
{
    const std::uint32_t domain_id = static_cast<std::uint32_t>(IntegerOption(argc, argv, "--domain-id", 0));
    const std::string node_name = Option(argc, argv, "--node-name", "fixture_node");
    const std::string topic = Option(argc, argv, "--topic", "/astra_tools/chatter");
    const int rate_hz = IntegerOption(argc, argv, "--rate-hz", 20);
    const std::string backend = Option(argc, argv, "--backend", "");
    const int period_ms = (rate_hz > 0) ? (1000 / rate_hz) : 50;

    std::signal(SIGTERM, OnSignal);
    std::signal(SIGINT, OnSignal);

    try
    {
        astra::rclcpp::ContextOptions options;
        options.domain_id = domain_id;
        if (!backend.empty())
        {
            options.backend_name = backend;
        }
        const astra::rclcpp::Context::SharedPtr context = astra::rclcpp::Context::make_shared(options);
        const astra::rclcpp::Node::SharedPtr node =
            astra::rclcpp::Node::make_shared(node_name, "/", context);
        astra::rclcpp::QoS qos(100);
        qos.keep_last(100).reliable().durability_volatile();
        const auto publisher = node->create_publisher<astra::fixture::Chatter>(topic, qos);
        // A subscriber exists so that "topic info" reports one writer and one reader and
        // `astra node info` reports both kinds of endpoint. Nothing needs to be taken.
        const auto subscription = node->create_subscription<astra::fixture::Chatter>(
            topic, qos, [](const astra::fixture::Chatter&) {});
        // A real node spins: the 1 Hz discovery heartbeat is a wall timer of this node, so a
        // fixture that never spun would send exactly one sample and then stay silent - and
        // `astra node list` would have nothing to report (docs/design/astra_rclcpp.md §3.10).
        astra::rclcpp::SingleThreadedExecutor executor(context);
        executor.add_node(node);

        const std::string type_name = astra::rclcpp::type_support_of<astra::fixture::Chatter>()->type_name();
        std::printf("ready pid=%d node=%s topic=%s type=%s\n", static_cast<int>(::getpid()), node_name.c_str(),
                    topic.c_str(), type_name.c_str());
        std::fflush(stdout);

        std::int64_t counter = 0;
        while (!g_stop.load(std::memory_order_relaxed))
        {
            astra::fixture::Chatter message;
            message.text = "frame-" + std::to_string(counter);
            message.counter = counter;
            ++counter;
            publisher->publish(message);
            // Sleep in small steps so SIGTERM is honoured within a few milliseconds, and
            // give the node's timers a chance to run on the way.
            const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(period_ms);
            while (!g_stop.load(std::memory_order_relaxed) && std::chrono::steady_clock::now() < until)
            {
                executor.spin_once(std::chrono::milliseconds(1));
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
        }
        static_cast<void>(subscription);
        static_cast<void>(publisher);
        node->shutdown();
        context->shutdown();
    }
    catch (const std::exception& failure)
    {
        std::fprintf(stderr, "fixture: %s\n", failure.what());
        return 1;
    }
    return 0;
}
