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

#include <atomic>
#include <regex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "astra/logging/format.hpp"
#include "astra/logging/log_record.hpp"
#include "astra/logging/severity.hpp"
#include "test_util.hpp"

namespace logging = astra::logging;
using astra_logging_test::make_record;

namespace
{

    /// Every case runs against a clean, default format and restores it afterwards:
    /// the format is process-wide state.
    class FormatTest : public ::testing::Test
    {
    protected:
        void SetUp() override
        {
            logging::set_formatter(logging::Formatter{});
            logging::set_format_pattern("");
        }
        void TearDown() override
        {
            logging::set_formatter(logging::Formatter{});
            logging::set_format_pattern("");
        }
    };

} // namespace

TEST_F(FormatTest, DefaultPatternHasNoFileLineAndNoPidTid)
{
    EXPECT_EQ(std::string(logging::kDefaultFormatPattern), logging::format_pattern());

    const std::string line = logging::format_record(make_record(logging::Severity::Info, "hello"), false);
    const std::regex expected(R"(^\[\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}\.\d{9}\] \[INFO\] \[unit\]: hello$)");
    EXPECT_TRUE(std::regex_match(line, expected)) << line;
    EXPECT_EQ(std::string::npos, line.find("unit.cc"));
}

TEST_F(FormatTest, CustomPatternCanBringBackFileLineAndIds)
{
    logging::set_format_pattern("[{severity}] {file}:{line} {logger}/{pid}/{tid} {message}");
    const std::string line = logging::format_record(make_record(logging::Severity::Warn, "boom"), false);
    EXPECT_EQ(std::string("[WARN] unit.cc:42 unit/9/7 boom"), line);
}

TEST_F(FormatTest, DoubleBracesAreLiteralBraces)
{
    logging::set_format_pattern("{{x}} {message}");
    const std::string line = logging::format_record(make_record(logging::Severity::Info, "m"), false);
    EXPECT_EQ(std::string("{x} m"), line);
}

TEST_F(FormatTest, UnknownPlaceholderThrowsAndKeepsThePreviousPattern)
{
    logging::set_format_pattern("[{message}]");
    EXPECT_THROW(logging::set_format_pattern("[{nope}]"), std::invalid_argument);
    EXPECT_EQ(std::string("[{message}]"), logging::format_pattern());
}

TEST_F(FormatTest, UnterminatedPlaceholderThrows)
{
    EXPECT_THROW(logging::set_format_pattern("[{message"), std::invalid_argument);
}

TEST_F(FormatTest, EmptyPatternRestoresTheDefault)
{
    logging::set_format_pattern("[{message}]");
    logging::set_format_pattern("");
    EXPECT_EQ(std::string(logging::kDefaultFormatPattern), logging::format_pattern());
}

TEST_F(FormatTest, FormatterCallbackOverridesThePatternAndCanBeCleared)
{
    logging::set_format_pattern("[{message}]");
    logging::set_formatter([](const logging::LogRecord& record, bool use_color)
    {
        EXPECT_FALSE(use_color);
        return std::string("custom:") + record.message;
    });
    EXPECT_EQ(std::string("custom:hi"), logging::format_record(make_record(logging::Severity::Info, "hi"), false));

    logging::set_formatter(logging::Formatter{});
    // 回到该用例先前设置的 pattern（"[{message}]"），不是回到默认格式。
    EXPECT_EQ(std::string("[hi]"), logging::format_record(make_record(logging::Severity::Info, "hi"), false));
}

TEST_F(FormatTest, ColorOnlyWrapsTheSeverityField)
{
    const logging::LogRecord record = make_record(logging::Severity::Error, "colored");
    const std::string plain = logging::format_record(record, false);
    const std::string colored = logging::format_record(record, true);
    EXPECT_EQ(std::string::npos, plain.find("\033["));
    EXPECT_NE(std::string::npos, colored.find("\033[31mERROR\033[0m"));
    EXPECT_EQ(plain.size() + std::string("\033[31m\033[0m").size(), colored.size());
    EXPECT_EQ(std::string::npos, colored.find("\033[2;"));
}

TEST_F(FormatTest, ChangingThePatternWhileLoggingIsSafe)
{
    std::atomic<bool> stop{false};
    std::atomic<std::size_t> rendered{0};

    std::vector<std::thread> workers;
    workers.reserve(4);
    for (int index = 0; index < 4; ++index)
    {
        workers.emplace_back([&stop, &rendered]()
        {
            while (!stop.load(std::memory_order_relaxed))
            {
                const std::string line = logging::format_record(make_record(logging::Severity::Info, "race"), false);
                EXPECT_FALSE(line.empty());
                rendered.fetch_add(1, std::memory_order_relaxed);
            }
        });
    }
    for (int index = 0; index < 200; ++index)
    {
        logging::set_format_pattern(index % 2 == 0 ? "[{severity}] {message}" : "[{message}] ({severity})");
    }
    stop.store(true, std::memory_order_relaxed);
    for (std::thread& worker : workers)
    {
        worker.join();
    }
    EXPECT_GT(rendered.load(), 0u);
}
