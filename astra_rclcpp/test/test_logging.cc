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
// The ASTRA_* printf macros of astra_rclcpp (docs/design/astra_rclcpp.md §3.7):
// printf rendering, the record fields a sink sees, bounded truncation, level
// filtering, and the streaming macros of astra_logging still working next to them.

#include <gtest/gtest.h>

#include <cstddef>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#include "astra/logging/alog.hpp"
#include "astra/logging/logging.hpp"
#include "astra/logging/sink.hpp"
#include "astra/rclcpp/logging.hpp"

namespace
{

    using astra::logging::Logger;
    using astra::logging::LogRecord;
    using astra::logging::Severity;

    /// Keep every record, so a test can assert on the fields a sink receives instead
    /// of on a rendered line. OstreamSink is deliberately not used here: the record
    /// fields (severity, file, line, logger name) are the contract.
    class RecordingSink final : public astra::logging::Sink
    {
    public:
        void write(const LogRecord& record) override
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            records_.push_back(record);
        }

        std::vector<LogRecord> records()
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            return records_;
        }

    private:
        std::mutex mutex_;
        std::vector<LogRecord> records_;
    };

    class LoggingTest : public ::testing::Test
    {
    protected:
        void SetUp() override
        {
            astra::logging::initialize();
            astra::logging::set_async(false);
            sink_ = std::make_shared<RecordingSink>();
            astra::logging::set_sinks({sink_});
            astra::logging::set_default_level(Severity::Warn);
            logger_ = &astra::logging::get_logger("astra_rclcpp_test_logging");
            logger_->set_level(Severity::Trace);
        }

        std::shared_ptr<RecordingSink> sink_;
        Logger* logger_ = nullptr;
    };

    TEST_F(LoggingTest, PrintfConversionsAreRendered)
    {
        const std::string text = "chatter";
        const std::size_t count = 7;
        const int pid = 42;
        const int expected_line = __LINE__ + 1;
        ASTRA_INFO(*logger_, "topic %s count %zu ratio %.2f pid %d", text.c_str(), count, 1.5, pid);

        const std::vector<LogRecord> records = sink_->records();
        ASSERT_EQ(records.size(), 1U);
        EXPECT_EQ(records[0].message, "topic chatter count 7 ratio 1.50 pid 42");
        EXPECT_EQ(records[0].severity, Severity::Info);
        EXPECT_STREQ(records[0].logger_name, "astra_rclcpp_test_logging");
        EXPECT_NE(std::string(records[0].file).find("test_logging.cc"), std::string::npos) << records[0].file;
        EXPECT_EQ(records[0].line, expected_line);
        EXPECT_GT(records[0].stamp_ns, 0);
        EXPECT_GT(records[0].thread_id, 0);
        EXPECT_GT(records[0].process_id, 0);
    }

    TEST_F(LoggingTest, EveryMacroReportsItsSeverity)
    {
        ASTRA_TRACE(*logger_, "level %d", 0);
        ASTRA_DEBUG(*logger_, "level %d", 1);
        ASTRA_INFO(*logger_, "level %d", 2);
        ASTRA_WARN(*logger_, "level %d", 3);
        ASTRA_ERROR(*logger_, "level %d", 4);
        ASTRA_FATAL(*logger_, "level %d", 5);

        const std::vector<LogRecord> records = sink_->records();
        ASSERT_EQ(records.size(), 6U);
        const std::vector<Severity> expected{Severity::Trace, Severity::Debug, Severity::Info,
                                            Severity::Warn,  Severity::Error, Severity::Fatal};
        for (std::size_t index = 0; index < records.size(); ++index)
        {
            EXPECT_EQ(records[index].severity, expected[index]) << "record " << index;
            EXPECT_EQ(records[index].message, "level " + std::to_string(index));
        }
        EXPECT_EQ(astra::logging::to_string(records[3].severity), std::string("WARN"));
    }

    TEST_F(LoggingTest, OverlongMessageIsTruncatedAndTerminated)
    {
        // 4096 characters plus the "huge=" prefix cannot fit the 1024-byte buffer, so
        // the record must carry exactly 1023 characters of it: truncated, terminated,
        // and never the tail of a partial write.
        const std::string huge(4096, 'x');
        ASTRA_INFO(*logger_, "huge=%s", huge.c_str());

        const std::vector<LogRecord> records = sink_->records();
        ASSERT_EQ(records.size(), 1U);
        EXPECT_EQ(records[0].message.size(), 1023U);
        EXPECT_EQ(records[0].message.compare(0, 5, "huge="), 0);
        EXPECT_EQ(records[0].message.find('\0'), std::string::npos);
        EXPECT_EQ(records[0].message.find_first_not_of('x', 5), std::string::npos);
    }

    TEST_F(LoggingTest, LevelBelowTheFilterProducesNoRecord)
    {
        logger_->set_level(Severity::Warn);
        ASTRA_INFO(*logger_, "filtered %s", "out");
        ASTRA_DEBUG(*logger_, "filtered %s", "out");
        EXPECT_TRUE(sink_->records().empty());

        ASTRA_WARN(*logger_, "kept %s", "in");
        const std::vector<LogRecord> records = sink_->records();
        ASSERT_EQ(records.size(), 1U);
        EXPECT_EQ(records[0].message, "kept in");
    }

    TEST_F(LoggingTest, OstreamSinkReceivesTheRenderedLine)
    {
        // The public sink path end to end: OstreamSink (TEST ONLY) hands out the
        // canonical line, which is what a console reader sees.
        std::ostringstream rendered;
        astra::logging::set_sinks({std::make_shared<astra::logging::OstreamSink>(rendered)});

        // 默认格式不含 file:line（见 astra_logging 的 format.hpp）；这里显式改成带它们，
        // 顺便证明"记录里确实带着 file/line，只是默认不打印"。
        astra::logging::set_format_pattern("[{severity}] {file}:{line} [{logger}]: {message}");
        const int expected_line = __LINE__ + 1;
        ASTRA_INFO(*logger_, "Publish: '%s' count %d", "chatter", 3);

        const std::string line = rendered.str();
        EXPECT_NE(line.find("[INFO]"), std::string::npos) << line;
        EXPECT_NE(line.find("test_logging.cc:" + std::to_string(expected_line)), std::string::npos) << line;
        EXPECT_NE(line.find("[astra_rclcpp_test_logging]"), std::string::npos) << line;
        EXPECT_NE(line.find("Publish: 'chatter' count 3"), std::string::npos) << line;
        EXPECT_FALSE(line.empty());
        EXPECT_EQ(line.back(), '\n');
        astra::logging::set_format_pattern("");
    }

    TEST_F(LoggingTest, StreamingFamilyCoexistsWithThePrintfFamily)
    {
        // ALOGI is astra_logging's streaming macro (an object-like macro that
        // expands to a temporary stream) and ASTRA_INFO is this module's printf
        // macro: both spellings live in one translation unit, which is exactly what a
        // shared name would have made impossible.
        astra::logging::set_default_level(Severity::Trace);
        ALOGI << "stream " << 42;
        ALOGW << "warned";
        ASTRA_INFO(*logger_, "printf %s", "family");

        const std::vector<LogRecord> records = sink_->records();
        ASSERT_EQ(records.size(), 3U);
        EXPECT_EQ(records[0].message, "stream 42");
        EXPECT_EQ(records[0].severity, Severity::Info);
        EXPECT_STREQ(records[0].logger_name, "astra");
        EXPECT_EQ(records[1].severity, Severity::Warn);
        EXPECT_STREQ(records[1].logger_name, "astra");
        EXPECT_EQ(records[2].message, "printf family");
        EXPECT_STREQ(records[2].logger_name, "astra_rclcpp_test_logging");
    }

} // namespace
