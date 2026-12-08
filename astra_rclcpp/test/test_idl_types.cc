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
// The IDL path of astra_rclcpp (docs/design/astra_rclcpp.md 3.9): Publisher<T> and
// Subscription<T> of a type astra_idl generated, in one process and across a process
// boundary.
//
//   TwoMessagePackagesCoexistInOneProcess   one process, two packages, two topics
//   IdlTypeCrossesAProcessBoundary          another process publishes, this one receives
//   IdlTypeReceivesAcrossAProcessBoundary   this one publishes, another process receives
//
// The other process is idl_status_peer.cc, spawned on the topic it is told and asserting
// the sample it exchanged; the IDL type is aos.status.msg.DeviceInfo of
// examples/idl/status.idl, generated at build time with TYPE_SUPPORT_BRIDGE.

#include <gtest/gtest.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "aos/status/msg/device_info.hpp"
#include "astra/typesupport/type_support.hpp"
#include "astra/test/rclcpp/v1/gear_report.hpp"
#include "astra/test/rclcpp/v1/vehicle_state.hpp"
#include "rclcpp_test_support.hpp"

// posix_spawn() takes the environment explicitly.
extern char** environ;

namespace
{

    using astra::rclcpp::Context;
    using astra::rclcpp::Node;
    using astra::rclcpp::QoS;
    using astra::rclcpp::SingleThreadedExecutor;
    using astra::rclcpp::SubscriptionOptions;
    using astra::test::rclcpp::v1::VehicleState;
    using DeviceInfo = aos::status::msg::DeviceInfo;
    using astra_rclcpp_test::MakeContext;
    using astra_rclcpp_test::WaitFor;

    /// The IDL fully qualified name, i.e. what the graph has to report for the topic.
    constexpr char kIdlTypeName[] = "aos::status::msg::DeviceInfo";

    /// The sample the peer process publishes and expects (idl_status_peer.cc).
    constexpr char kPeerModel[] = "s6a-peer";
    constexpr std::int32_t kPeerCores = 42;

    std::chrono::milliseconds kCrossProcessBudget(20000);

    const std::string& PeerPath()
    {
        static const std::string path = ASTRA_RCLCPP_IDL_PEER;
        return path;
    }

    /// The canonical sample: except for model and cores it is exactly what
    /// idl_status_peer.cc publishes and accepts, so either process can be the producer.
    DeviceInfo MakeDevice(const std::string& model, std::int32_t cores)
    {
        DeviceInfo device;
        device.model = model;
        device.cores = cores;
        device.usage_percent = 12.5F;
        device.core_usage_percent = {1.0F, 2.5F};
        device.temperature_c = 50.5F;
        device.power_mode = "MAXN";
        device.cpu_model = "orion";
        device.machine_id = "peer-1";
        return device;
    }

    /// One child process of the peer program, killed and reaped on destruction.
    class PeerProcess
    {
    public:
        explicit PeerProcess(const std::vector<std::string>& arguments)
        {
            // posix_spawn() copies the argument vector into the new image synchronously, so
            // these strings only have to live for the call.
            std::vector<std::string> owned;
            owned.push_back(PeerPath());
            for (const std::string& argument : arguments)
            {
                owned.push_back(argument);
            }
            std::vector<char*> argv;
            argv.reserve(owned.size() + 1);
            for (std::string& argument : owned)
            {
                argv.push_back(const_cast<char*>(argument.c_str()));
            }
            argv.push_back(nullptr);
            spawn_error_ = ::posix_spawn(&pid_, PeerPath().c_str(), nullptr, nullptr, argv.data(), environ);
            if (spawn_error_ != 0)
            {
                pid_ = -1;
            }
        }

        ~PeerProcess()
        {
            if (pid_ > 0)
            {
                ::kill(pid_, SIGKILL);
                int status = 0;
                while (::waitpid(pid_, &status, 0) < 0 && errno == EINTR)
                {
                }
            }
        }

        PeerProcess(const PeerProcess&) = delete;
        PeerProcess& operator=(const PeerProcess&) = delete;

        bool started() const { return spawn_error_ == 0; }

        int spawn_error() const { return spawn_error_; }

        /// True while the child runs; reaps it once it is gone.
        bool Running()
        {
            if (pid_ <= 0)
            {
                return false;
            }
            int status = 0;
            const pid_t reaped = ::waitpid(pid_, &status, WNOHANG);
            if (reaped != pid_)
            {
                return reaped == 0; // 0: still running, -1: already gone
            }
            pid_ = -1;
            exit_code_ = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
            return false;
        }

        /// The exit status of the child once it is gone, -1 while it runs or when it was
        /// killed by a signal.
        int exit_code() const { return pid_ > 0 ? -1 : exit_code_; }

        /// Wait up to @p budget for the child to exit; -1 when it is still running.
        int WaitUntil(std::chrono::milliseconds budget)
        {
            const auto deadline = std::chrono::steady_clock::now() + budget;
            while (std::chrono::steady_clock::now() < deadline)
            {
                if (!Running())
                {
                    return exit_code_;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            return -1;
        }

    private:
        pid_t pid_{-1};
        int spawn_error_;
        int exit_code_{-1};
    };

    /// The graph entry of @p topic, empty when the topic is not in the graph yet.
    Context::GraphTopic GraphEntryOf(const std::shared_ptr<Context>& context, const std::string& topic)
    {
        for (const Context::GraphTopic& entry : context->get_topic_names_and_types())
        {
            if (entry.name == topic)
            {
                return entry;
            }
        }
        return Context::GraphTopic();
    }

} // namespace

/// docs/design/astra_rclcpp.md §3.9: the ops branch of type_support_of<T>() serves a
/// generated IDL type, and it does so for every message package: two types of two
/// packages keep their own identity in one process (D21: the type is the switch).
TEST(IdlTypes, TwoMessagePackagesCoexistInOneProcess)
{
    const astra::typesupport::TypeSupportPtr idl_support = astra::rclcpp::type_support_of<DeviceInfo>();
    ASSERT_TRUE(idl_support);
    EXPECT_STREQ(idl_support->type_name(), kIdlTypeName);
    EXPECT_TRUE(astra::typesupport::is_valid_schema_hash(idl_support->schema_hash()));
    EXPECT_STREQ(idl_support->schema_hash(), aos::status::msg::DeviceInfo_descriptor.schema_hash);
    // One adapter per type: the identity a caller compares is stable across calls.
    EXPECT_EQ(idl_support.get(), astra::rclcpp::type_support_of<DeviceInfo>().get());
    // The other package answers for its own type, with its own identity.
    const astra::typesupport::TypeSupportPtr test_package_support =
        astra::rclcpp::type_support_of<VehicleState>();
    ASSERT_TRUE(test_package_support);
    EXPECT_STRNE(test_package_support->type_name(), idl_support->type_name());
    EXPECT_STRNE(test_package_support->schema_hash(), idl_support->schema_hash());
    EXPECT_STREQ(test_package_support->schema_hash(), astra::test::rclcpp::v1::VehicleState_descriptor.schema_hash);

    // The adapter is a complete TypeSupportHandle: the XCDR1 codec and a message deleter that
    // releases an IDL aggregate (not a pointer into a message pool) work through the
    // erased interface (docs/design/astra_typesupport.md §9.10 and §7.3).
    std::unique_ptr<void, astra::typesupport::MessageDeleter> created = idl_support->create_message();
    ASSERT_TRUE(created);
    const DeviceInfo sample = MakeDevice("adapter", 7);
    std::vector<std::uint8_t> bytes;
    ASSERT_TRUE(idl_support->serialize(&sample, bytes));
    ASSERT_FALSE(bytes.empty());
    ASSERT_TRUE(idl_support->deserialize(bytes, created.get()));
    const DeviceInfo* decoded = static_cast<const DeviceInfo*>(created.get());
    EXPECT_EQ(decoded->model, "adapter");
    EXPECT_EQ(decoded->cores, 7);
    EXPECT_EQ(decoded->core_usage_percent.size(), 2u);

    // Two topics of one process: each sample reaches its own subscription, and neither
    // subscription is confused by the type of the other package.
    constexpr std::uint32_t kDomain = 60;
    std::shared_ptr<Context> context = MakeContext(kDomain);
    auto node = Node::make_shared("mixed_types", "/s6a", context);
    auto test_publisher = node->create_publisher<VehicleState>("/s6a/mixed/test_package", QoS(10));
    auto idl_publisher = node->create_publisher<DeviceInfo>("/s6a/mixed/idl", QoS(10));

    SubscriptionOptions subscription_options;
    subscription_options.use_intra_process = false;
    std::mutex mutex;
    std::vector<VehicleState> test_received;
    std::vector<DeviceInfo> idl_received;
    auto test_subscription = node->create_subscription<VehicleState>(
        "/s6a/mixed/test_package", QoS(10),
        [&mutex, &test_received](std::shared_ptr<const VehicleState> message)
        {
            std::lock_guard<std::mutex> lock(mutex);
            test_received.push_back(*message);
        },
        subscription_options);
    auto idl_subscription = node->create_subscription<DeviceInfo>(
        "/s6a/mixed/idl", QoS(10),
        [&mutex, &idl_received](std::shared_ptr<const DeviceInfo> message)
        {
            std::lock_guard<std::mutex> lock(mutex);
            idl_received.push_back(*message);
        },
        subscription_options);

    SingleThreadedExecutor executor(context);
    executor.add_node(node);

    VehicleState state;
    state.speed_mps = 30.0;
    state.frame_id = "odom";
    state.stamp_ns = 424242;
    const DeviceInfo device = MakeDevice("mixed", 8);

    const auto deadline = std::chrono::steady_clock::now() + astra_rclcpp_test::kTransportBudget;
    while (std::chrono::steady_clock::now() < deadline)
    {
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (!test_received.empty() && !idl_received.empty())
            {
                break;
            }
        }
        test_publisher->publish(state);
        idl_publisher->publish(device);
        executor.spin_once(std::chrono::milliseconds(20));
    }

    std::lock_guard<std::mutex> lock(mutex);
    ASSERT_FALSE(test_received.empty()) << "the VehicleState sample never arrived";
    ASSERT_FALSE(idl_received.empty()) << "the IDL sample never arrived";
    EXPECT_DOUBLE_EQ(test_received.back().speed_mps, 30.0);
    EXPECT_EQ(test_received.back().frame_id, "odom");
    EXPECT_EQ(idl_received.back().model, "mixed");
    EXPECT_EQ(idl_received.back().cores, 8);
    EXPECT_EQ(idl_received.back().core_usage_percent.size(), 2u);
}

/// The acceptance criterion: Subscription<a generated IDL type> receives what another
/// process published, and the discovery graph reports the IDL fully qualified name (the
/// business identity of the topic) with the schema hash of that type.
TEST(IdlTypes, IdlTypeCrossesAProcessBoundary)
{
    constexpr std::uint32_t kDomain = 62;
    const std::string topic = "/s6a/cross_process/idl";
    // This process first: the reader has to exist before the writer starts publishing, or
    // the volatile durability of the default QoS would drop everything published between the
    // two (a reader that joins late receives only what follows its own match).
    std::shared_ptr<Context> context = MakeContext(kDomain);
    auto node = Node::make_shared("idl_listener", "/s6a", context);
    SubscriptionOptions subscription_options;
    subscription_options.use_intra_process = false;
    std::mutex mutex;
    std::string received_model;
    std::int32_t received_cores = 0;
    std::atomic<int> received{0};
    auto subscription = node->create_subscription<DeviceInfo>(
        topic, QoS(10),
        [&](std::shared_ptr<const DeviceInfo> message)
        {
            std::lock_guard<std::mutex> lock(mutex);
            received_model = message->model;
            received_cores = message->cores;
            received.fetch_add(1);
        },
        subscription_options);

    SingleThreadedExecutor executor(context);
    executor.add_node(node);

    PeerProcess peer({"--role", "publish", "--topic", topic, "--domain", "62", "--count", "80"});
    ASSERT_TRUE(peer.started()) << "posix_spawn failed: " << peer.spawn_error();

    ASSERT_TRUE(WaitFor(
        [&]
        {
            // Spin here instead of in WaitFor(): only the executor's own wait set sees the
            // DDS reader, so a poll without spinning would never take the sample.
            executor.spin_once(std::chrono::milliseconds(20));
            return received.load() > 0;
        },
        kCrossProcessBudget))
        << "no sample of " << kIdlTypeName << " arrived from the other process";
    {
        std::lock_guard<std::mutex> lock(mutex);
        EXPECT_EQ(received_model, kPeerModel);
        EXPECT_EQ(received_cores, kPeerCores);
    }

    // docs/design/astra_rclcpp.md §3.11: the graph carries the business identity of the
    // topic, so a tool sees the IDL name and the schema hash, not a vendor type name.
    std::string graph_type;
    std::string graph_hash;
    ASSERT_TRUE(WaitFor(
        [&]
        {
            const Context::GraphTopic entry = GraphEntryOf(context, topic);
            graph_type = entry.type_name;
            graph_hash = entry.schema_hash;
            return !graph_type.empty();
        },
        kCrossProcessBudget))
        << "the topic " << topic << " never appeared in the graph";
    EXPECT_EQ(graph_type, kIdlTypeName);
    EXPECT_EQ(graph_hash, std::string(aos::status::msg::DeviceInfo_descriptor.schema_hash));

    EXPECT_EQ(peer.WaitUntil(kCrossProcessBudget), 0) << "the publishing process failed";
}

/// The other direction: what this process publishes with Publisher<a generated IDL type>
/// is received, field by field, by another process.
TEST(IdlTypes, IdlTypeReceivesAcrossAProcessBoundary)
{
    constexpr std::uint32_t kDomain = 63;
    const std::string topic = "/s6a/cross_process/idl_out";
    PeerProcess peer({"--role", "subscribe", "--topic", topic, "--domain", "63", "--timeout-ms", "20000"});
    ASSERT_TRUE(peer.started()) << "posix_spawn failed: " << peer.spawn_error();

    std::shared_ptr<Context> context = MakeContext(kDomain);
    auto node = Node::make_shared("idl_talker", "/s6a", context);
    auto publisher = node->create_publisher<DeviceInfo>(topic, QoS(10));
    SingleThreadedExecutor executor(context);
    executor.add_node(node);

    const DeviceInfo device = MakeDevice(kPeerModel, kPeerCores);
    const auto deadline = std::chrono::steady_clock::now() + kCrossProcessBudget;
    while (std::chrono::steady_clock::now() < deadline)
    {
        if (!peer.Running())
        {
            break;
        }
        publisher->publish(device);
        // A node with only a publisher has nothing to wait for, so the pacing is explicit.
        executor.spin_once(std::chrono::milliseconds(1));
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    EXPECT_FALSE(peer.Running()) << "the subscribing process never finished";
    EXPECT_EQ(peer.exit_code(), 0) << "the subscribing process rejected the sample";
}
