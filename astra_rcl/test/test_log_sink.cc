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

#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "astra/logging/format.hpp"
#include "astra/logging/kind.hpp"
#include "astra/logging/logging.hpp"
#include "astra/logging/sink.hpp"
#include "astra/rcl/context.hpp"
#include "astra/rcl/errors.hpp"
#include "astra/rcl/node.hpp"
#include "astra/rcl/publisher.hpp"
#include "astra/rcl/subscription.hpp"

#include "idl_type_support.hpp"
#include "rcl_test_support.hpp"

namespace
{

    using astra_rcl_test::kDefaultBackendPath;
    using astra_rcl_test::kOtherSchemaHash;
    using astra_rcl_test::kVehicleStateSchemaHash;
    using astra_rcl_test::kVehicleStateTypeName;
    using astra_rcl_test::LastError;
    using astra_rcl_test::OptionsFor;
    using astra_rcl_test::VehicleState;

    constexpr std::uint32_t kTestDomain = 92;
    constexpr std::chrono::milliseconds kDeliveryBudget(8000);
    constexpr std::chrono::milliseconds kPollSlice(10);

    /// Redirects the process' stderr into a temporary file and reads it back.
    ///
    /// Second piece of evidence for the same record: astra_logging renders one line and
    /// hands it to *every* configured sink, so a ConsoleSink on stderr must carry the
    /// same text as the OstreamSink this test asserts on first.
    class StderrCapture
    {
    public:
        StderrCapture()
        {
            file_ = std::tmpfile();
            if (file_ == nullptr)
            {
                return;
            }
            saved_ = ::dup(STDERR_FILENO);
            if (saved_ < 0)
            {
                std::fclose(file_);
                file_ = nullptr;
                return;
            }
            static_cast<void>(::dup2(::fileno(file_), STDERR_FILENO));
        }

        ~StderrCapture()
        {
            if (file_ == nullptr)
            {
                return;
            }
            static_cast<void>(::dup2(saved_, STDERR_FILENO));
            static_cast<void>(::close(saved_));
            std::fclose(file_);
        }

        StderrCapture(const StderrCapture&) = delete;
        StderrCapture& operator=(const StderrCapture&) = delete;

        bool valid() const { return file_ != nullptr; }

        std::string Read()
        {
            if (file_ == nullptr)
            {
                return std::string();
            }
            std::fflush(stderr);
            if (::lseek(::fileno(file_), 0, SEEK_SET) < 0)
            {
                return std::string();
            }
            std::string text;
            char buffer[4096];
            const ssize_t got = ::read(::fileno(file_), buffer, sizeof(buffer));
            if (got > 0)
            {
                text.assign(buffer, static_cast<std::size_t>(got));
            }
            return text;
        }

    private:
        std::FILE* file_{nullptr};
        int saved_{-1};
    };

    /// docs/03 D2: astra_rmw may not depend on astra_logging, so astra_rcl registers a
    /// LogSink bridge at init. This test drives a real backend diagnostic (a sample with
    /// a foreign schema hash on a subscribed topic) and asserts that it came out of a
    /// *Sink of this process*: astra_logging is a shared library, so the registry is
    /// process wide and the sink installed here is the sink astra_rcl dispatches into.
    class LogSinkBridgeTest : public ::testing::Test
    {
    protected:
        void SetUp() override
        {
            astra::logging::initialize();
            astra::logging::set_default_level(astra::logging::Kind::Debug);
            ostream_sink_ = std::make_shared<astra::logging::OstreamSink>(captured_);
            console_sink_ = std::make_shared<astra::logging::ConsoleSink>(stderr, false);
            astra::logging::set_sinks({ostream_sink_, console_sink_});
            // This case is about *which* logger the bridge dispatches into, and the logger
            // name is a programmatic handle rather than a rendered component (docs/03 D24:
            // the line carries the process name, not the logger name). A formatter keeps
            // the level and the name in the line without asking for a component that no
            // longer exists; the timestamp is still prepended by astra_logging.
            astra::logging::set_formatter([](const astra::logging::LogRecord& record, bool)
                                          {
                                              return "[" + std::string(astra::logging::to_string(record.kind)) +
                                                     "] [" + record.logger_name + "] " + record.message;
                                          });
        }

        void TearDown() override
        {
            // The sinks hold references to captured_ and stderr, which die with this
            // fixture: drop the list before that happens.
            astra::logging::set_sinks({});
            astra::logging::set_formatter(astra::logging::Formatter{});
            astra::logging::set_format_pattern("");
            static_cast<void>(astra_rcl_subscription_fini(&subscription_));
            static_cast<void>(astra_rcl_publisher_fini(&publisher_));
            static_cast<void>(astra_rcl_node_fini(&node_));
            static_cast<void>(astra_rcl_shutdown_context(&context_));
        }

        StderrCapture stderr_capture_;
        std::ostringstream captured_;
        std::shared_ptr<astra::logging::Sink> ostream_sink_;
        std::shared_ptr<astra::logging::Sink> console_sink_;
        astra_rcl_context_t context_{};
        astra_rcl_node_t node_{};
        astra_rcl_publisher_t publisher_{};
        astra_rcl_subscription_t subscription_{};
    };

} // namespace

TEST_F(LogSinkBridgeTest, BackendDiagnosticsReachAnInProcessSink)
{
    ASSERT_TRUE(stderr_capture_.valid());

    const astra_rcl_init_options_t options =
        OptionsFor(ASTRA_RCL_DEFAULT_BACKEND_NAME, kDefaultBackendPath, kTestDomain);
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_init_context(&context_, &options)) << LastError();
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_node_init(&node_, "log_sink", "/rcl", &context_)) << LastError();

    const astra_rcl_message_type_support_t expected =
        astra_rcl_test::Make<VehicleState>(kVehicleStateTypeName, kVehicleStateSchemaHash);
    const astra_rcl_message_type_support_t foreign =
        astra_rcl_test::Make<VehicleState>(kVehicleStateTypeName, kOtherSchemaHash);
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_subscription_init(&subscription_, &node_, &expected, "/rcl/log", nullptr, 8))
        << LastError();
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_publisher_init(&publisher_, &node_, &foreign, "/rcl/log", nullptr))
        << LastError();

    VehicleState outgoing;
    outgoing.vehicle_id = "foreign-schema";
    VehicleState incoming;

    const auto deadline = std::chrono::steady_clock::now() + kDeliveryBudget;
    std::string record;
    while (std::chrono::steady_clock::now() < deadline)
    {
        ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_publish(&publisher_, &outgoing)) << LastError();
        std::this_thread::sleep_for(kPollSlice);
        bool taken = false;
        // The drain inside take() is what produces the backend warning.
        ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_take(&subscription_, &incoming, &taken)) << LastError();
        EXPECT_FALSE(taken) << "the backend must drop a foreign sample";
        record = captured_.str();
        if (record.find("schema_hash") != std::string::npos)
        {
            break;
        }
    }

    // 1) the record reached the sink object installed in this process.
    ASSERT_NE(std::string::npos, record.find("schema_hash"))
        << "no backend diagnostic reached the configured sink; captured so far:\n"
        << record;
    EXPECT_NE(std::string::npos, record.find("dropped a sample with schema_hash")) << record;
    // 2) ... with the canonical record fields astra_logging renders for every sink.
    EXPECT_NE(std::string::npos, record.find("[WARN]")) << record;
    // The logger name embeds the backend ("astra.rcl.rmw.<backend>"); assert the stable
    // half so this case does not break when the default middleware changes (docs/03 D20).
    EXPECT_NE(std::string::npos, record.find("[astra.rcl.rmw.")) << record;
    // 3) the second sink of the same registry sees the same record.
    const std::string on_stderr = stderr_capture_.Read();
    EXPECT_NE(std::string::npos, on_stderr.find("dropped a sample with schema_hash")) << on_stderr;
    // 4) and the dispatch counters of that registry moved.
    EXPECT_GT(astra::logging::statistics().written, 0U);
}

TEST_F(LogSinkBridgeTest, FailedInitInstallsNoBridge)
{
    // A failed init must leave nothing behind: the next context that comes up is the
    // one that installs the sink.
    astra_rcl_context_t context{};
    const astra_rcl_init_options_t options = OptionsFor("no_such_backend", nullptr, kTestDomain);
    EXPECT_EQ(ASTRA_RCL_RET_NOT_FOUND, astra_rcl_init_context(&context, &options));
    EXPECT_EQ(nullptr, context.impl);
}
