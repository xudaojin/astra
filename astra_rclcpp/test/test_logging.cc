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
// Logging of the C++ client layer (docs/design/astra_rclcpp.md §3.7): the only
// user-facing interface is astra_logging's six streaming macros, exactly as a node
// writes them. These cases pin the record fields a sink sees, the level filter, and
// the rendered line.

#include <gtest/gtest.h>

#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#include "astra/logging/alog.hpp"
#include "astra/logging/format.hpp"
#include "astra/logging/kind.hpp"
#include "astra/logging/logging.hpp"
#include "astra/logging/sink.hpp"

namespace
{

    using astra::logging::Kind;
    using astra::logging::Logger;
    using astra::logging::LogRecord;

    /// Keep every record, so a test can assert on the fields a sink receives instead
    /// of on a rendered line. OstreamSink is deliberately not used here: the record
    /// fields (kind, file, line, function, logger name) are the contract.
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
            astra::logging::set_default_level(Kind::Warn);
            // The macros write to the default logger, so its own override is what keeps
            // the whole family visible while the process default stays at Warn.
            logger_ = &astra::logging::get_logger(astra::logging::kDefaultLoggerName);
            logger_->set_level(Kind::Trace);
        }

        void TearDown() override
        {
            logger_->set_level(Kind::Trace);
            astra::logging::set_default_level(Kind::Trace);
        }

        std::shared_ptr<RecordingSink> sink_;
        Logger* logger_ = nullptr;
    };

    TEST_F(LoggingTest, StreamingMacroCarriesEveryField)
    {
        const std::string text = "chatter";
        const std::size_t count = 7;
        const int expected_line = __LINE__ + 1;
        ALOGI << "topic " << text << " count " << count;

        const std::vector<LogRecord> records = sink_->records();
        ASSERT_EQ(records.size(), 1U);
        EXPECT_EQ(records[0].message, "topic chatter count 7");
        EXPECT_EQ(records[0].kind, Kind::Info);
        EXPECT_STREQ(records[0].logger_name, astra::logging::kDefaultLoggerName);
        EXPECT_NE(std::string(records[0].file).find("test_logging.cc"), std::string::npos) << records[0].file;
        EXPECT_EQ(records[0].line, expected_line);
        // __builtin_FUNCTION() of a gtest body names the enclosing member function.
        EXPECT_STREQ("TestBody", records[0].function);
        EXPECT_GT(records[0].stamp_ns, 0);
        EXPECT_GT(records[0].thread_id, 0);
        EXPECT_GT(records[0].process_id, 0);
    }

    TEST_F(LoggingTest, EveryMacroReportsItsKind)
    {
        // The suffix selects the kind: one macro per kind, and nothing else to choose from.
        ALOGT << "kind " << 0;
        ALOGD << "kind " << 1;
        ALOGI << "kind " << 2;
        ALOGW << "kind " << 3;
        ALOGE << "kind " << 4;
        ALOGF << "kind " << 5;

        const std::vector<LogRecord> records = sink_->records();
        ASSERT_EQ(records.size(), 6U);
        const std::vector<Kind> expected{Kind::Trace, Kind::Debug, Kind::Info, Kind::Warn, Kind::Error, Kind::Fatal};
        for (std::size_t index = 0; index < records.size(); ++index)
        {
            EXPECT_EQ(records[index].kind, expected[index]) << "record " << index;
            EXPECT_EQ(records[index].message, "kind " + std::to_string(index));
            EXPECT_STREQ(records[index].logger_name, astra::logging::kDefaultLoggerName);
        }
        EXPECT_EQ(astra::logging::to_string(records[3].kind), std::string("WARN"));
    }

    TEST_F(LoggingTest, LevelBelowTheFilterProducesNoRecord)
    {
        logger_->set_level(Kind::Warn);
        ALOGI << "filtered out";
        ALOGD << "filtered out";
        EXPECT_TRUE(sink_->records().empty());

        ALOGW << "kept in";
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

        const int default_line = __LINE__ + 1;
        ALOGI << "Publish: 'chatter'";
        const std::string default_text = rendered.str();
        // Timestamp [Level] [ProgressName] Message: the line ends with the message, and the
        // logger name of the record never becomes a rendered field.
        EXPECT_NE(default_text.find(" [INFO] "), std::string::npos) << default_text;
        EXPECT_NE(default_text.find("] Publish: 'chatter'\n"), std::string::npos) << default_text;
        EXPECT_EQ(default_text.find("[astra]"), std::string::npos) << default_text;
        static_cast<void>(default_line);

        // File Context is an optional component, off by default and switched on here.
        astra::logging::set_file_context_enabled(true);
        rendered.str(std::string());
        const int expected_line = __LINE__ + 1;
        ALOGW << "drop";
        const std::string file_text = rendered.str();
        EXPECT_NE(file_text.find(" [WARN] "), std::string::npos) << file_text;
        EXPECT_NE(file_text.find(" [test_logging.cc:" + std::to_string(expected_line) + "]"), std::string::npos)
            << file_text;
        astra::logging::set_file_context_enabled(false);
    }

    TEST_F(LoggingTest, FunctionNameIsAnOptionalComponent)
    {
        std::ostringstream rendered;
        astra::logging::set_sinks({std::make_shared<astra::logging::OstreamSink>(rendered)});
        astra::logging::set_function_name_enabled(true);
        ALOGE << "boom";
        const std::string line = rendered.str();
        EXPECT_NE(line.find(" [TestBody]"), std::string::npos) << line;
        astra::logging::set_function_name_enabled(false);
    }

} // namespace
