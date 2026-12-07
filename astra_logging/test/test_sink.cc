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
#include <sys/stat.h>

#include <cstdio>
#include <memory>
#include <regex>
#include <string>

#include "astra/logging/detail/format.hpp"
#include "astra/logging/format.hpp"
#include "astra/logging/sink.hpp"
#include "test_util.hpp"

namespace logging = astra::logging;
using astra_logging_test::expected_process_name;
using astra_logging_test::make_record;
using astra_logging_test::TempDirectory;

namespace
{

    std::string read_file(std::FILE* file)
    {
        std::fflush(file);
        std::fseek(file, 0, SEEK_END);
        const long size = std::ftell(file);
        std::rewind(file);
        std::string content;
        if (size > 0)
        {
            content.resize(static_cast<size_t>(size));
            const size_t read = std::fread(&content[0], 1, content.size(), file);
            content.resize(read);
        }
        return content;
    }

    std::string read_path(const std::string& path)
    {
        std::FILE* file = std::fopen(path.c_str(), "rb");
        if (file == nullptr)
        {
            return std::string();
        }
        const std::string content = read_file(file);
        std::fclose(file);
        return content;
    }

    size_t count_newlines(const std::string& text)
    {
        size_t count = 0;
        for (const char character : text)
        {
            if (character == '\n')
            {
                ++count;
            }
        }
        return count;
    }

    bool path_exists(const std::string& path)
    {
        struct stat info{};
        return ::stat(path.c_str(), &info) == 0;
    }

    std::string message_of(std::size_t index)
    {
        return "payload " + std::to_string(index) + " ............................";
    }

} // namespace

TEST(SinkTest, ConsoleSinkOnNonTtyHasNoColor)
{
    std::FILE* file = std::tmpfile();
    ASSERT_NE(nullptr, file);
    logging::ConsoleSink sink(file, true);
    EXPECT_FALSE(sink.color_enabled());
    sink.write(make_record(logging::Kind::Warn, "hello console"));
    sink.flush();
    const std::string content = read_file(file);
    std::fclose(file);
    EXPECT_EQ(std::string::npos, content.find("\033["));
    EXPECT_NE(std::string::npos, content.find("[WARN]"));
}

TEST(SinkTest, ConsoleSinkRendersTheCanonicalLine)
{
    std::FILE* file = std::tmpfile();
    ASSERT_NE(nullptr, file);
    logging::ConsoleSink sink(file, false);
    sink.write(make_record(logging::Kind::Error, "hello console"));
    sink.flush();
    std::string content = read_file(file);
    std::fclose(file);
    ASSERT_FALSE(content.empty());
    EXPECT_EQ('\n', content.back());
    content.pop_back();
    // 默认格式：时间戳 [级别] [进程名] 消息（file/function 是可选项，logger 名不占位）
    ASSERT_GE(content.size(), 23U) << content;
    EXPECT_TRUE(std::regex_match(content.substr(0, 23),
                                 std::regex(R"(^\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}\.\d{3}$)")))
        << content;
    EXPECT_EQ(" [ERROR] [" + expected_process_name() + "] hello console", content.substr(23)) << content;
}

TEST(SinkTest, FormatterColorizesOnlyTheLevelField)
{
    const logging::LogRecord record = make_record(logging::Kind::Warn, "colored");
    const std::string plain = logging::format_record(record, false);
    const std::string colored = logging::format_record(record, true);
    EXPECT_EQ(std::string::npos, plain.find("\033["));
    EXPECT_NE(std::string::npos, colored.find("\033[33mWARN\033[0m"));
    EXPECT_EQ(plain.size() + std::string("\033[33m\033[0m").size(), colored.size());
}

TEST(SinkTest, FormatterFallsBackOnMissingFields)
{
    logging::LogRecord record;
    const std::string line = logging::format_record(record, false);
    // A default-constructed record carries the zero kind (Trace) and an empty message.
    EXPECT_NE(std::string::npos, line.find("[TRACE]"));
    EXPECT_EQ(std::string::npos, line.find("[]")); // 进程名不会是空组件，logger 名也不是组件
    EXPECT_EQ(std::string::npos, line.find("unknown"));

    // 打开两个可选组件后，缺 file/function 的记录渲染成 unknown 而不是空字段。
    logging::set_file_context_enabled(true);
    logging::set_function_name_enabled(true);
    const std::string filled = logging::format_record(record, false);
    EXPECT_NE(std::string::npos, filled.find(" [unknown:0] [unknown]")) << filled;
    logging::set_file_context_enabled(false);
    logging::set_function_name_enabled(false);
}

TEST(SinkTest, OstreamSinkWritesTheCanonicalLine)
{
    std::ostringstream stream;
    logging::OstreamSink sink(stream);
    sink.write(make_record(logging::Kind::Info, "to stream"));
    sink.flush();
    EXPECT_NE(std::string::npos, stream.str().find(" [INFO] [" + expected_process_name() + "] to stream\n"))
        << stream.str();
    EXPECT_EQ(std::string::npos, stream.str().find("[unit]"));
}

TEST(SinkTest, FileSinkWritesEveryRecord)
{
    TempDirectory directory;
    ASSERT_FALSE(directory.path().empty());
    const std::string path = directory.file("plain.log");
    logging::FileSink sink(path, 0, 1);
    EXPECT_TRUE(sink.is_open());
    EXPECT_EQ(path, sink.path());
    for (int index = 0; index < 5; ++index)
    {
        sink.write(make_record(logging::Kind::Info, message_of(index)));
    }
    sink.flush();
    EXPECT_EQ(5u, count_newlines(read_path(path)));
    EXPECT_FALSE(path_exists(path + ".1"));
    EXPECT_EQ(0u, sink.rotation_failures());
}

TEST(SinkTest, FileSinkRotatesBySize)
{
    TempDirectory directory;
    ASSERT_FALSE(directory.path().empty());
    const std::string path = directory.file("rotate.log");
    logging::FileSink sink(path, 250, 32);
    for (int index = 0; index < 20; ++index)
    {
        sink.write(make_record(logging::Kind::Info, message_of(index)));
    }
    sink.flush();
    EXPECT_TRUE(path_exists(path + ".1"));
    EXPECT_TRUE(path_exists(path + ".2"));
    EXPECT_EQ(0u, sink.rotation_failures());
    EXPECT_LT(count_newlines(read_path(path)), 20u);
    size_t lines = 0;
    for (int index = 0; index <= 40; ++index)
    {
        lines += count_newlines(read_path(index == 0 ? path : path + "." + std::to_string(index)));
    }
    EXPECT_EQ(20u, lines);
}

TEST(SinkTest, FileSinkRotationFailureKeepsWriting)
{
    TempDirectory directory;
    ASSERT_FALSE(directory.path().empty());
    const std::string path = directory.file("blocked.log");
    logging::FileSink sink(path, 200, 3);
    ASSERT_TRUE(sink.is_open());
    // A read-only directory makes every rename (rotation) fail while the already
    // opened file stays writable.
    ASSERT_EQ(0, ::chmod(directory.path().c_str(), 0500));
    for (int index = 0; index < 10; ++index)
    {
        sink.write(make_record(logging::Kind::Info, message_of(index)));
    }
    sink.flush();
    ASSERT_EQ(0, ::chmod(directory.path().c_str(), 0700));
    EXPECT_GE(sink.rotation_failures(), 1u);
    EXPECT_EQ(10u, count_newlines(read_path(path)));
    EXPECT_FALSE(path_exists(path + ".1"));
    EXPECT_TRUE(sink.is_open());
}

TEST(SinkTest, FileSinkDoesNotRotateWhenMaxBytesIsZero)
{
    TempDirectory directory;
    ASSERT_FALSE(directory.path().empty());
    const std::string path = directory.file("unbounded.log");
    logging::FileSink sink(path, 0, 4);
    for (int index = 0; index < 50; ++index)
    {
        sink.write(make_record(logging::Kind::Info, message_of(index)));
    }
    sink.flush();
    EXPECT_EQ(50u, count_newlines(read_path(path)));
    EXPECT_FALSE(path_exists(path + ".1"));
}

TEST(SinkTest, FileSinkReportsMissingParentDirectory)
{
    logging::FileSink sink("/astra_logging_no_such_directory/out.log", 100, 2);
    EXPECT_FALSE(sink.is_open());
    sink.write(make_record(logging::Kind::Info, "lost"));
    sink.flush();
    EXPECT_EQ(0u, sink.rotation_failures());
}
