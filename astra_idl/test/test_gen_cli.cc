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

#include <cstddef>
#include <string>
#include <vector>

#include "test_util.hpp"

namespace
{

    /// Runs astra_gen over the checked in fixture and returns the command result.
    astra_idl_test::CommandResult run_generator(const astra_idl_test::TempDir& directory,
                                                const std::string& output_name, std::string* descriptor_path)
    {
        *descriptor_path = directory.file("fixture.pb");
        const astra_idl_test::CommandResult protoc = astra_idl_test::make_descriptor_set(
            astra_idl_test::proto_dir(),
            {astra_idl_test::proto_dir() + "/vehicle_state.proto", astra_idl_test::proto_dir() + "/header.proto",
             astra_idl_test::proto_dir() + "/enum_only.proto", astra_idl_test::proto_dir() + "/no_package.proto"},
            *descriptor_path);
        if (protoc.exit_code != 0)
        {
            return protoc;
        }
        return astra_idl_test::run_command(astra_idl_test::astra_gen_path() + " " +
                                           astra_idl_test::shell_quote(*descriptor_path) + " " +
                                           astra_idl_test::shell_quote(directory.file(output_name)));
    }

    /// True when @p name is one of the two suffixes astra_gen emits. The golden
    /// directory also carries human documentation, which is not generator output.
    bool is_generated_file(const std::string& name)
    {
        constexpr const char* kSuffixes[] = {".astra.hpp", ".astra.cc"};
        for (const char* suffix : kSuffixes)
        {
            const std::string tail(suffix);
            if (name.size() >= tail.size() && name.compare(name.size() - tail.size(), tail.size(), tail) == 0)
            {
                return true;
            }
        }
        return false;
    }

    std::vector<std::string> split_lines(const std::string& text)
    {
        std::vector<std::string> lines;
        std::string current;
        for (const char character : text)
        {
            if (character == '\n')
            {
                lines.push_back(current);
                current.clear();
            }
            else
            {
                current.push_back(character);
            }
        }
        if (!current.empty())
        {
            lines.push_back(current);
        }
        return lines;
    }

} // namespace

TEST(GenCli, WritesTheGoldenFilesByteForByte)
{
    astra_idl_test::TempDir directory;
    ASSERT_FALSE(directory.path().empty());
    std::string descriptor;
    const astra_idl_test::CommandResult result = run_generator(directory, "out", &descriptor);
    ASSERT_EQ(result.exit_code, 0) << result.error;
    EXPECT_NE(result.output.find("astra_gen: 6 file(s) written, 1 file(s) skipped"), std::string::npos)
        << result.output;

    // golden/ also holds .clang-format and README.md (documentation for humans,
    // not generator output), so only the generated suffix counts.
    std::vector<std::string> golden;
    for (const std::string& name : astra_idl_test::list_directory(astra_idl_test::golden_dir()))
    {
        if (is_generated_file(name))
        {
            golden.push_back(name);
        }
    }
    ASSERT_FALSE(golden.empty());
    for (const std::string& name : golden)
    {
        std::string generated;
        std::string expected;
        ASSERT_TRUE(astra_idl_test::read_file(directory.file("out") + "/" + name, &generated))
            << "astra_gen did not write " << name;
        ASSERT_TRUE(astra_idl_test::read_file(astra_idl_test::golden_dir() + "/" + name, &expected));
        EXPECT_EQ(generated, expected) << name << " differs from test/golden/" << name;
    }
    std::vector<std::string> written;
    for (const std::string& name : astra_idl_test::list_directory(directory.file("out")))
    {
        if (is_generated_file(name))
        {
            written.push_back(name);
        }
    }
    EXPECT_EQ(written, golden);
}

TEST(GenCli, SkipsMessageFreeFilesOnStdout)
{
    astra_idl_test::TempDir directory;
    ASSERT_FALSE(directory.path().empty());
    std::string descriptor;
    const astra_idl_test::CommandResult result = run_generator(directory, "out", &descriptor);
    ASSERT_EQ(result.exit_code, 0) << result.error;
    EXPECT_NE(result.output.find("astra_gen: skip 'enum_only.proto': no message definitions"), std::string::npos)
        << result.output;
    EXPECT_FALSE(astra_idl_test::file_exists(directory.file("out") + "/enum_only.astra.hpp"));
    EXPECT_FALSE(astra_idl_test::file_exists(directory.file("out") + "/enum_only.astra.cc"));
}

TEST(GenCli, ReportsGeneratedFilesInFileNameOrder)
{
    astra_idl_test::TempDir directory;
    ASSERT_FALSE(directory.path().empty());
    std::string descriptor;
    const astra_idl_test::CommandResult result = run_generator(directory, "out", &descriptor);
    ASSERT_EQ(result.exit_code, 0) << result.error;

    const std::vector<std::string> expected = {
        "astra_gen: skip 'enum_only.proto': no message definitions (enums: 1, services: 1)",
        "astra_gen: generated 'header.astra.hpp'",
        "astra_gen: generated 'header.astra.cc'",
        "astra_gen: generated 'no_package.astra.hpp'",
        "astra_gen: generated 'no_package.astra.cc'",
        "astra_gen: generated 'vehicle_state.astra.hpp'",
        "astra_gen: generated 'vehicle_state.astra.cc'",
        "astra_gen: 6 file(s) written, 1 file(s) skipped",
    };
    EXPECT_EQ(split_lines(result.output), expected);
}

TEST(GenCli, RepeatedRunsAreByteIdentical)
{
    astra_idl_test::TempDir directory;
    ASSERT_FALSE(directory.path().empty());
    std::string descriptor;
    const astra_idl_test::CommandResult first = run_generator(directory, "one", &descriptor);
    ASSERT_EQ(first.exit_code, 0) << first.error;
    const astra_idl_test::CommandResult second =
        astra_idl_test::run_command(astra_idl_test::astra_gen_path() + " " + astra_idl_test::shell_quote(descriptor) +
                                    " " + astra_idl_test::shell_quote(directory.file("two")));
    ASSERT_EQ(second.exit_code, 0) << second.error;
    EXPECT_EQ(first.output, second.output);

    const std::vector<std::string> files = astra_idl_test::list_directory(directory.file("one"));
    ASSERT_FALSE(files.empty());
    EXPECT_EQ(files, astra_idl_test::list_directory(directory.file("two")));
    for (const std::string& name : files)
    {
        std::string first_bytes;
        std::string second_bytes;
        ASSERT_TRUE(astra_idl_test::read_file(directory.file("one") + "/" + name, &first_bytes));
        ASSERT_TRUE(astra_idl_test::read_file(directory.file("two") + "/" + name, &second_bytes));
        EXPECT_EQ(first_bytes, second_bytes) << name;
    }
}

TEST(GenCli, FailsOnAMissingDescriptorSet)
{
    astra_idl_test::TempDir directory;
    ASSERT_FALSE(directory.path().empty());
    const std::string missing = directory.file("missing.pb");
    const astra_idl_test::CommandResult result =
        astra_idl_test::run_command(astra_idl_test::astra_gen_path() + " " + astra_idl_test::shell_quote(missing) +
                                    " " + astra_idl_test::shell_quote(directory.file("out")));
    EXPECT_EQ(result.exit_code, 1);
    EXPECT_NE(result.error.find("astra_gen: error:"), std::string::npos) << result.error;
    EXPECT_NE(result.error.find("missing.pb"), std::string::npos) << result.error;
}

TEST(GenCli, RejectsAWrongInvocation)
{
    const astra_idl_test::CommandResult result = astra_idl_test::run_command(astra_idl_test::astra_gen_path());
    EXPECT_EQ(result.exit_code, 2);
    EXPECT_NE(result.error.find("usage: astra_gen <descriptor_set.pb> <out_dir>"), std::string::npos) << result.error;
}
