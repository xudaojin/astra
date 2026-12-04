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

#include <memory>
#include <string>

#include "astra/logging/alog.hpp"
#include "astra/logging/logging.hpp"
#include "astra/logging/severity.hpp"
#include "test_util.hpp"

namespace logging = astra::logging;
using astra_logging_test::CapturingSink;
using astra_logging_test::InsertCounter;

namespace
{

    std::shared_ptr<CapturingSink> configure_capture(logging::Severity default_level)
    {
        auto capture = std::make_shared<CapturingSink>();
        logging::initialize();
        logging::set_async(false);
        logging::set_sinks({capture});
        logging::set_default_level(default_level);
        logging::get_logger(logging::kDefaultLoggerName).set_level(default_level);
        return capture;
    }

} // namespace

TEST(AlogTest, FilteredStatementCallsNoInsertionOperator)
{
    const auto capture = configure_capture(logging::Severity::Warn);
    int insertions = 0;
    ALOGD << InsertCounter{&insertions};
    ALOGI << InsertCounter{&insertions};
    EXPECT_EQ(0, insertions);
    EXPECT_EQ(0u, capture->count());

    ALOGW << InsertCounter{&insertions};
    EXPECT_EQ(1, insertions);
    ASSERT_EQ(1u, capture->count());
    EXPECT_EQ("inserted", capture->records().front().message);
}

TEST(AlogTest, RecordCarriesEveryField)
{
    const auto capture = configure_capture(logging::Severity::Debug);
    ALOGI << "DDS " << 42 << " " << std::string("works");
    const std::vector<logging::LogRecord> records = capture->records();
    ASSERT_EQ(1u, records.size());
    const logging::LogRecord& record = records.front();
    EXPECT_EQ("DDS 42 works", record.message);
    EXPECT_EQ(logging::Severity::Info, record.severity);
    EXPECT_STREQ(logging::kDefaultLoggerName, record.logger_name);
    EXPECT_NE(std::string::npos, std::string(record.file).find("test_alog.cc"));
    EXPECT_GT(record.line, 0);
    EXPECT_GT(record.stamp_ns, 0);
    EXPECT_GT(record.process_id, 0);
    EXPECT_GT(record.thread_id, 0);
}

TEST(AlogTest, EveryMacroMapsToItsSeverity)
{
    const auto capture = configure_capture(logging::Severity::Trace);
    ALOGT << "trace";
    ALOGD << "debug";
    ALOGI << "info";
    ALOGW << "warn";
    ALOGE << "error";
    ALOGF << "fatal";
    const std::vector<logging::LogRecord> records = capture->records();
    ASSERT_EQ(6u, records.size());
    for (int index = 0; index < logging::kSeverityCount; ++index)
    {
        EXPECT_EQ(static_cast<logging::Severity>(index), records[static_cast<size_t>(index)].severity);
    }
    EXPECT_EQ("fatal", records.back().message);
}

TEST(AlogTest, NamedMacroUsesTheGivenLoggerAndSeverity)
{
    const auto capture = configure_capture(logging::Severity::Trace);
    ALOG_NAMED("dds", logging::Severity::Error) << "reader timeout";
    const std::vector<logging::LogRecord> records = capture->records();
    ASSERT_EQ(1u, records.size());
    EXPECT_STREQ("dds", records.front().logger_name);
    EXPECT_EQ(logging::Severity::Error, records.front().severity);
    EXPECT_EQ("reader timeout", records.front().message);
}

TEST(AlogTest, NamedMacroHonoursThatLoggersOwnLevel)
{
    const auto capture = configure_capture(logging::Severity::Trace);
    logging::get_logger("dds.quiet").set_level(logging::Severity::Fatal);
    ALOG_NAMED("dds.quiet", logging::Severity::Error) << "suppressed by logger level";
    EXPECT_EQ(0u, capture->count());
}

TEST(AlogTest, MacroIsAnExpressionSoIfElseNeedsNoBraces)
{
    const auto capture = configure_capture(logging::Severity::Trace);
    int branch = 0;
    if (branch == 0)
        ALOGI << "then";
    else
        ALOGI << "else";
    EXPECT_EQ(1u, capture->count());

    branch = 1;
    if (branch == 0)
        ALOGI << "then";
    else
        ALOGI << "else";
    EXPECT_EQ(2u, capture->count());
    EXPECT_EQ("then", capture->records()[0].message);
    EXPECT_EQ("else", capture->records()[1].message);
}

TEST(AlogTest, RecordAfterShutdownIsDroppedInsteadOfCrashing)
{
    const auto capture = configure_capture(logging::Severity::Trace);
    ALOGI << "before shutdown";
    ASSERT_EQ(1u, capture->count());
    logging::shutdown();
    const logging::Statistics before = logging::statistics();
    ALOGI << "after shutdown " << 1 << " " << std::string("still safe");
    EXPECT_EQ(1u, capture->count());
    EXPECT_EQ(before.written, logging::statistics().written);
    logging::initialize();
}

TEST(AlogTest, EmptyStatementStillEmitsAnEmptyMessage)
{
    const auto capture = configure_capture(logging::Severity::Info);
    ALOGI;
    ASSERT_EQ(1u, capture->count());
    EXPECT_EQ("", capture->records().front().message);
}
