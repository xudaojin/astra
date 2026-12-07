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

#include "astra/logging/detail/format.hpp"
#include "astra/logging/format.hpp"
#include "astra/logging/kind.hpp"
#include "astra/logging/log_record.hpp"
#include "test_util.hpp"

namespace logging = astra::logging;
using astra_logging_test::expected_process_name;
using astra_logging_test::make_record;

namespace
{

    /// Every case runs against a clean, default configuration and restores it
    /// afterwards: the format (pattern, formatter, both component switches) is
    /// process-wide state.
    class FormatTest : public ::testing::Test
    {
    protected:
        void SetUp() override { reset(); }
        void TearDown() override { reset(); }

        static void reset()
        {
            logging::set_formatter(logging::Formatter{});
            logging::set_format_pattern("");
            logging::set_progress_name_enabled(true);
            logging::set_file_context_enabled(false);
            logging::set_function_name_enabled(false);
        }
    };

} // namespace

TEST_F(FormatTest, DefaultLineIsTimestampLevelProgressNameAndMessage)
{
    EXPECT_EQ(std::string(logging::kDefaultFormatPattern), logging::format_pattern());

    const std::string line = logging::format_record(make_record(logging::Kind::Info, "hello"), false);
    // 23 is the length of the canonical stamp "YYYY-MM-DD hh:mm:ss.sss".
    ASSERT_GE(line.size(), 23U) << line;
    EXPECT_TRUE(std::regex_match(line.substr(0, 23), std::regex(R"(^\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}\.\d{3}$)")))
        << line;
    EXPECT_EQ(" [INFO] [" + expected_process_name() + "] hello", line.substr(23)) << line;

    // The two default-off components stay out of the default line, and the logger name
    // is a programmatic handle now, not a rendered field.
    EXPECT_EQ(std::string::npos, line.find("unit.cc"));
    EXPECT_EQ(std::string::npos, line.find("unit_function"));
    EXPECT_EQ(std::string::npos, line.find("[unit]"));
}

TEST_F(FormatTest, TimestampKeepsMillisecondPrecision)
{
    // stamp 1700000000123456789 ns: the fractional part is 123.456789 ms, and the
    // rendered field keeps exactly three digits (the local time zone does not touch
    // the fraction, so the assertion is portable).
    const std::string line = logging::format_record(make_record(logging::Kind::Info, "ms"), false);
    EXPECT_NE(std::string::npos, line.find(".123 [INFO] [")) << line;
    // Exactly three fractional digits: no fourth digit before the space.
    const std::size_t dot = line.find('.');
    ASSERT_NE(std::string::npos, dot);
    EXPECT_EQ(' ', line.at(dot + 4)) << line;
}

TEST_F(FormatTest, FileContextIsAnOptionalComponent)
{
    EXPECT_FALSE(logging::file_context_enabled());
    logging::set_file_context_enabled(true);
    EXPECT_TRUE(logging::file_context_enabled());
    const std::string line = logging::format_record(make_record(logging::Kind::Warn, "boom"), false);
    EXPECT_EQ(std::string::npos, line.find("unit_function"));
    EXPECT_NE(std::string::npos, line.find(" [unit.cc:42]")) << line;
    EXPECT_EQ(']', line.back()) << line;
}

TEST_F(FormatTest, FunctionNameIsAnOptionalComponent)
{
    EXPECT_FALSE(logging::function_name_enabled());
    logging::set_function_name_enabled(true);
    EXPECT_TRUE(logging::function_name_enabled());
    const std::string line = logging::format_record(make_record(logging::Kind::Warn, "boom"), false);
    EXPECT_EQ(std::string::npos, line.find("unit.cc"));
    EXPECT_NE(std::string::npos, line.find(" [unit_function]")) << line;
    EXPECT_EQ(']', line.back()) << line;
}

TEST_F(FormatTest, BothOptionalComponentsAreIndependentAndOrdered)
{
    logging::set_file_context_enabled(true);
    logging::set_function_name_enabled(true);
    const std::string line = logging::format_record(make_record(logging::Kind::Error, "both"), false);
    EXPECT_NE(std::string::npos, line.find(" both [unit.cc:42] [unit_function]")) << line;
}

TEST_F(FormatTest, ProgressNameIsEnabledByDefaultAndCanBeTurnedOff)
{
    EXPECT_TRUE(logging::progress_name_enabled());
    const std::string with_name = logging::format_record(make_record(logging::Kind::Info, "shown"), false);
    EXPECT_NE(std::string::npos, with_name.find(" [" + expected_process_name() + "] shown")) << with_name;

    logging::set_progress_name_enabled(false);
    EXPECT_FALSE(logging::progress_name_enabled());
    const std::string without_name = logging::format_record(make_record(logging::Kind::Info, "shown"), false);
    // The whole component goes: no name, no empty bracket pair, no second space.
    EXPECT_EQ(std::string::npos, without_name.find(expected_process_name())) << without_name;
    EXPECT_EQ(std::string::npos, without_name.find("[]")) << without_name;
    EXPECT_EQ(" [INFO] shown", without_name.substr(23)) << without_name;
}

TEST_F(FormatTest, ProgressNameIsTheSameForEveryLineOfTheProcess)
{
    const std::string first = logging::format_record(make_record(logging::Kind::Info, "first"), false);
    const std::string second = logging::format_record(make_record(logging::Kind::Fatal, "second"), false);
    const std::string rendered = "[" + expected_process_name() + "]";
    const std::size_t first_at = first.find(rendered);
    const std::size_t second_at = second.find(rendered);
    ASSERT_NE(std::string::npos, first_at) << first;
    ASSERT_NE(std::string::npos, second_at) << second;
    // One value per process, not one per record: the two lines carry the same component.
    EXPECT_EQ(first.substr(first_at, rendered.size()), second.substr(second_at, rendered.size()));
}

TEST_F(FormatTest, ProgressNameCoexistsWithEveryOtherPlaceholder)
{
    logging::set_format_pattern("{time} {level} [{progress_name}] {file}:{line} {function} {message}");
    logging::set_file_context_enabled(true);
    logging::set_function_name_enabled(true);
    const std::string line = logging::format_record(make_record(logging::Kind::Warn, "placed"), false);
    EXPECT_NE(std::string::npos, line.find("WARN [" + expected_process_name() + "] unit.cc:42 unit_function placed"))
        << line;
    // A component the pattern already places is not appended a second time.
    EXPECT_EQ(std::string::npos, line.find("placed [")) << line;
}

TEST_F(FormatTest, LoggerNameIsNotAPlaceholderAnyMore)
{
    // The component table has no logger row, so the placeholder table has no {logger}:
    // the name is a programmatic handle (Logger::name()) and {progress_name} is what
    // tells processes apart.
    try
    {
        logging::set_format_pattern("{time} [{logger}] {message}");
        FAIL() << "{logger} must be rejected: the placeholder set follows the component table";
    }
    catch (const std::invalid_argument& error)
    {
        const std::string message = error.what();
        EXPECT_NE(std::string::npos, message.find("{logger}")) << message;
        EXPECT_NE(std::string::npos, message.find("{progress_name}")) << message;
    }
    // A rejected pattern changes nothing.
    EXPECT_EQ(std::string(logging::kDefaultFormatPattern), logging::format_pattern());
}

TEST_F(FormatTest, PatternWithoutTimeIsRejectedBecauseTheTimestampCannotBeDisabled)
{
    logging::set_format_pattern("{time} [{level}] {message}");
    try
    {
        logging::set_format_pattern("[{level}] {message}");
        FAIL() << "a pattern without {time} must be rejected";
    }
    catch (const std::invalid_argument& error)
    {
        const std::string message = error.what();
        EXPECT_NE(std::string::npos, message.find("timestamp cannot be disabled")) << message;
        EXPECT_NE(std::string::npos, message.find("{time}")) << message;
    }
    // A rejected pattern changes nothing: the previous one is still in force.
    EXPECT_EQ(std::string("{time} [{level}] {message}"), logging::format_pattern());
}

TEST_F(FormatTest, PatternPlaceholdersCoverFileLineAndFunction)
{
    logging::set_format_pattern("{time} {file}:{line} {function} {message}");
    // Nothing is rendered twice when the pattern already places a component.
    logging::set_file_context_enabled(true);
    logging::set_function_name_enabled(true);
    const std::string line = logging::format_record(make_record(logging::Kind::Info, "placed"), false);
    EXPECT_NE(std::string::npos, line.find(" unit.cc:42 unit_function placed")) << line;
}

TEST_F(FormatTest, DoubleBracesAreLiteralBraces)
{
    logging::set_format_pattern("{time} {{x}} {message}");
    const std::string line = logging::format_record(make_record(logging::Kind::Info, "m"), false);
    EXPECT_EQ(std::string(" {x} m"), line.substr(line.size() - 6)) << line;
    EXPECT_EQ(std::string::npos, line.find("{{")) << line;
}

TEST_F(FormatTest, UnknownPlaceholderThrowsAndKeepsThePreviousPattern)
{
    logging::set_format_pattern("{time} [{message}]");
    EXPECT_THROW(logging::set_format_pattern("{time} [{nope}]"), std::invalid_argument);
    EXPECT_EQ(std::string("{time} [{message}]"), logging::format_pattern());
}

TEST_F(FormatTest, UnterminatedPlaceholderThrows)
{
    EXPECT_THROW(logging::set_format_pattern("{time} [{message"), std::invalid_argument);
}

TEST_F(FormatTest, EmptyPatternRestoresTheDefaultAndKeepsTheTimestamp)
{
    logging::set_format_pattern("{time} [{level}] {message} {progress_name}");
    logging::set_format_pattern("");
    EXPECT_EQ(std::string(logging::kDefaultFormatPattern), logging::format_pattern());
    const std::string line = logging::format_record(make_record(logging::Kind::Info, "kept"), false);
    EXPECT_NE(std::string::npos, line.find("[INFO] [" + expected_process_name() + "] kept")) << line;
    EXPECT_EQ(std::string::npos, line.find("[unit]")) << line;
}

TEST_F(FormatTest, FormatterCallbackOverridesThePatternAndCanBeCleared)
{
    logging::set_format_pattern("{time} [{message}]");
    logging::set_formatter([](const logging::LogRecord& record, bool use_color)
    {
        EXPECT_FALSE(use_color);
        return std::string("custom:") + record.message;
    });
    // The custom renderer owns the line, but not the timestamp: it is prepended.
    const std::string custom = logging::format_record(make_record(logging::Kind::Info, "hi"), false);
    EXPECT_NE(std::string::npos, custom.find(".123 custom:hi")) << custom;

    logging::set_formatter(logging::Formatter{});
    // 回到该用例先前设置的 pattern（"{time} [{message}]"），不是回到默认格式。
    EXPECT_EQ(std::string(" [hi]"), logging::format_record(make_record(logging::Kind::Info, "hi"), false).substr(23));
}

TEST_F(FormatTest, FormatterThatAlreadyStartsWithTheTimestampIsLeftAlone)
{
    // A renderer that builds the canonical line itself must not get a second stamp.
    logging::set_formatter([](const logging::LogRecord& record, bool use_color)
    {
        static_cast<void>(use_color);
        return logging::detail::format_timestamp(record.stamp_ns) + " [" + logging::to_string(record.kind) + "] " +
               record.message;
    });
    const std::string line = logging::format_record(make_record(logging::Kind::Warn, "once"), false);
    EXPECT_NE(std::string::npos, line.find("[WARN] once")) << line;
    const std::regex expected(R"(^\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}\.\d{3} \[WARN\] once$)");
    EXPECT_TRUE(std::regex_match(line, expected)) << line;
}

TEST_F(FormatTest, ColorOnlyWrapsTheLevelField)
{
    const logging::LogRecord record = make_record(logging::Kind::Error, "colored");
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
            // Render first, then look at the flag: on a loaded machine the main thread
            // can finish all 200 pattern changes and set stop before a worker was ever
            // scheduled, which would make the assertion below observe zero renders
            // without anything being wrong.
            do
            {
                const std::string line = logging::format_record(make_record(logging::Kind::Info, "race"), false);
                EXPECT_FALSE(line.empty());
                rendered.fetch_add(1, std::memory_order_relaxed);
            } while (!stop.load(std::memory_order_relaxed));
        });
    }
    for (int index = 0; index < 200; ++index)
    {
        logging::set_format_pattern(index % 2 == 0 ? "{time} [{level}] {message}" : "{time} {message} ({level})");
    }
    stop.store(true, std::memory_order_relaxed);
    for (std::thread& worker : workers)
    {
        worker.join();
    }
    EXPECT_GT(rendered.load(), 0u);
}
