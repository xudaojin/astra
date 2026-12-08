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
 * @date    2026-12-09
 *****************************************************************************/
// The other process of astra_rclcpp.idl_types: one half of the IDL path that has to
// cross a process boundary (docs/design/astra_rclcpp.md 3.9, docs/07-idl-first-roadmap.md).
//
//   idl_status_peer --role publish   --topic /s6a/idl --domain 61 [--count 40]
//   idl_status_peer --role subscribe --topic /s6a/idl --domain 61 [--timeout-ms 15000]
//
// The type is aos.status.msg.DeviceInfo of examples/idl/status.idl, generated at build
// time by astra_generate_idl_types() with TYPE_SUPPORT_BRIDGE: this program therefore
// reaches its TypeSupportHandle through astra::rclcpp::type_support_of<T>() like any other
// message type, and never names the codec itself.
//
// Exit status: 0 on success, 1 on a failed assertion, 2 on a bad invocation.

#include <astra/rclcpp/rclcpp.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "aos/status/msg/device_info.hpp"

namespace
{

    constexpr char kTypeName[] = "aos::status::msg::DeviceInfo";
    constexpr char kModel[] = "s6a-peer";
    constexpr std::int32_t kCores = 42;
    constexpr float kUsage = 12.5F;

    struct Options
    {
        std::string role;
        std::string topic = "/s6a/idl/status";
        std::uint32_t domain = 61;
        std::size_t count = 40;
        std::int64_t timeout_ms = 15000;
    };

    void PrintUsage()
    {
        std::fprintf(stderr,
                     "usage: idl_status_peer --role publish|subscribe [--topic <name>] [--domain <id>]\n"
                     "                       [--count <n>] [--timeout-ms <ms>]\n");
    }

    bool ParseOptions(int argc, char** argv, Options* options)
    {
        for (int index = 1; index < argc; ++index)
        {
            const std::string argument = argv[index];
            if (index + 1 >= argc)
            {
                std::fprintf(stderr, "idl_status_peer: '%s' needs a value\n", argument.c_str());
                return false;
            }
            const std::string value = argv[++index];
            if (argument == "--role")
            {
                options->role = value;
            }
            else if (argument == "--topic")
            {
                options->topic = value;
            }
            else if (argument == "--domain")
            {
                options->domain = static_cast<std::uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
            }
            else if (argument == "--count")
            {
                options->count = static_cast<std::size_t>(std::strtoul(value.c_str(), nullptr, 10));
            }
            else if (argument == "--timeout-ms")
            {
                options->timeout_ms = std::strtoll(value.c_str(), nullptr, 10);
            }
            else
            {
                std::fprintf(stderr, "idl_status_peer: unknown option '%s'\n", argument.c_str());
                return false;
            }
        }
        return !options->role.empty();
    }

    /// The sample both roles agree on: every member kind the codec has to carry
    /// (string, integer, float, a sequence and the nested structs) with fixed values.
    aos::status::msg::DeviceInfo MakeDevice()
    {
        aos::status::msg::DeviceInfo device;
        device.model = kModel;
        device.cores = kCores;
        device.usage_percent = kUsage;
        device.core_usage_percent = {1.0F, 2.5F};
        device.temperature_c = 50.5F;
        device.power_mode = "MAXN";
        device.cpu_model = "orion";
        device.machine_id = "peer-1";
        return device;
    }

    bool CheckDevice(const aos::status::msg::DeviceInfo& device)
    {
        const bool ok = device.model == kModel && device.cores == kCores && device.usage_percent == kUsage &&
            device.core_usage_percent.size() == 2 && device.core_usage_percent[1] == 2.5F &&
            device.temperature_c == 50.5F && device.power_mode == "MAXN" && device.cpu_model == "orion" &&
            device.machine_id == "peer-1";
        if (!ok)
        {
            std::fprintf(stderr,
                         "idl_status_peer: the sample does not match: model='%s' cores=%d usage=%f members=%zu\n",
                         device.model.c_str(), device.cores, static_cast<double>(device.usage_percent),
                         device.core_usage_percent.size());
        }
        return ok;
    }

    std::shared_ptr<astra::rclcpp::Context> MakeContext(const Options& options)
    {
        astra::rclcpp::ContextOptions context_options;
        context_options.backend_name = ASTRA_RCL_DEFAULT_BACKEND_NAME;
        context_options.domain_id = options.domain;
        return astra::rclcpp::Context::make_shared(context_options);
    }

    int Publish(const Options& options)
    {
        std::shared_ptr<astra::rclcpp::Context> context = MakeContext(options);
        auto node = astra::rclcpp::Node::make_shared("idl_peer_publisher", "/s6a", context);
        auto publisher = node->create_publisher<aos::status::msg::DeviceInfo>(options.topic, astra::rclcpp::QoS(10));
        astra::rclcpp::SingleThreadedExecutor executor(context);
        executor.add_node(node);

        const aos::status::msg::DeviceInfo device = MakeDevice();
        for (std::size_t index = 0; index < options.count; ++index)
        {
            publisher->publish(device);
            // The pacing has to be explicit: a node that carries only a publisher has nothing
            // in its wait set, so spin_once() returns immediately and the loop would empty the
            // history long before a late joining reader matched -- volatile durability hands a
            // reader only what was published after the match.
            executor.spin_once(std::chrono::milliseconds(1));
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        std::printf("idl_status_peer: published %zu sample(s) of %s on %s\n", options.count, kTypeName,
                    options.topic.c_str());
        node->shutdown();
        context->shutdown();
        return 0;
    }

    int Subscribe(const Options& options)
    {
        std::shared_ptr<astra::rclcpp::Context> context = MakeContext(options);
        auto node = astra::rclcpp::Node::make_shared("idl_peer_subscriber", "/s6a", context);

        astra::rclcpp::SubscriptionOptions subscription_options;
        // The transport, not the in-process fast path: this process has to receive what the
        // other one published.
        subscription_options.use_intra_process = false;
        std::atomic<bool> matched{false};
        std::atomic<bool> mismatched{false};
        std::atomic<std::size_t> received{0};
        auto subscription = node->create_subscription<aos::status::msg::DeviceInfo>(
            options.topic, astra::rclcpp::QoS(10),
            [&matched, &mismatched, &received](std::shared_ptr<const aos::status::msg::DeviceInfo> message)
            {
                if (!CheckDevice(*message))
                {
                    mismatched.store(true);
                }
                received.fetch_add(1);
                matched.store(true);
            },
            subscription_options);

        astra::rclcpp::SingleThreadedExecutor executor(context);
        executor.add_node(node);

        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(options.timeout_ms);
        while (!matched.load() && std::chrono::steady_clock::now() < deadline)
        {
            executor.spin_once(std::chrono::milliseconds(20));
        }
        if (mismatched.load())
        {
            std::fprintf(stderr, "idl_status_peer: received a sample that does not match\n");
            return 1;
        }
        if (!matched.load())
        {
            std::fprintf(stderr, "idl_status_peer: no sample of %s arrived on %s within %lld ms\n", kTypeName,
                         options.topic.c_str(), static_cast<long long>(options.timeout_ms));
            return 1;
        }
        std::printf("idl_status_peer: received %zu sample(s) of %s on %s\n", received.load(), kTypeName,
                    options.topic.c_str());
        node->shutdown();
        context->shutdown();
        return 0;
    }

} // namespace

int main(int argc, char** argv)
{
    Options options;
    if (!ParseOptions(argc, argv, &options))
    {
        PrintUsage();
        return 2;
    }
    if (options.role == "publish")
    {
        return Publish(options);
    }
    if (options.role == "subscribe")
    {
        return Subscribe(options);
    }
    std::fprintf(stderr, "idl_status_peer: unknown role '%s'\n", options.role.c_str());
    PrintUsage();
    return 2;
}
