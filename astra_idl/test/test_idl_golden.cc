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
#include <sys/stat.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

#include "test_util.hpp"

namespace
{

    /// True for the two suffixes astra_idl_gen emits. The golden directory also
    /// carries human documentation, which is not generator output.
    bool is_generated_file(const std::string& name)
    {
        constexpr const char* kSuffixes[] = {".hpp", ".cc"};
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

    /// astra_idl_gen over one .idl into @p output.
    astra_idl_test::CommandResult run_generator_on(const std::string& idl, const std::string& output)
    {
        return astra_idl_test::run_command(astra_idl_test::idl_gen_path() + " -o " +
                                           astra_idl_test::shell_quote(output) + " " +
                                           astra_idl_test::shell_quote(idl));
    }

    /// astra_idl_gen over the S0 spike input (status.idl, nine structs) into @p output.
    astra_idl_test::CommandResult run_generator(const std::string& output)
    {
        return run_generator_on(astra_idl_test::idl_status_idl(), output);
    }

    /// Asserts that @p output holds exactly the generated files of @p golden_dir, byte
    /// for byte. The directories also carry human documentation, which is not output.
    void expect_matches_golden(const std::string& output, const std::string& golden_dir)
    {
        std::vector<std::string> golden;
        for (const std::string& name : astra_idl_test::list_directory(golden_dir))
        {
            if (is_generated_file(name))
            {
                golden.push_back(name);
            }
        }
        ASSERT_FALSE(golden.empty()) << golden_dir;
        for (const std::string& name : golden)
        {
            std::string generated;
            std::string expected;
            ASSERT_TRUE(astra_idl_test::read_file(output + "/" + name, &generated))
                << "astra_idl_gen did not write " << name;
            ASSERT_TRUE(astra_idl_test::read_file(golden_dir + "/" + name, &expected));
            EXPECT_EQ(generated, expected) << name << " differs from " << golden_dir << "/" << name;
        }

        std::vector<std::string> written;
        for (const std::string& name : astra_idl_test::list_directory(output))
        {
            if (is_generated_file(name))
            {
                written.push_back(name);
            }
        }
        std::sort(written.begin(), written.end());
        EXPECT_EQ(written, golden) << output << " carries a different file set than " << golden_dir;
    }

    /// Every regular file below @p root, recursively, relative to it and sorted.
    ///
    /// list_directory() is one level deep; the registry of docs/09-type-registry.md
    /// adds a directory per input .idl and those JSON files are generator output too.
    std::vector<std::string> list_files_recursive(const std::string& root)
    {
        std::vector<std::string> files;
        for (const std::string& name : astra_idl_test::list_directory(root))
        {
            struct stat info{};
            if (::stat((root + "/" + name).c_str(), &info) != 0)
            {
                continue;
            }
            if (S_ISDIR(info.st_mode))
            {
                for (const std::string& nested : list_files_recursive(root + "/" + name))
                {
                    files.push_back(name + "/" + nested);
                }
                continue;
            }
            files.push_back(name);
        }
        std::sort(files.begin(), files.end());
        return files;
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

TEST(IdlGolden, WritesTheGoldenFilesByteForByte)
{
    astra_idl_test::TempDir directory;
    ASSERT_FALSE(directory.path().empty());
    const astra_idl_test::CommandResult result = run_generator(directory.file("out"));
    ASSERT_EQ(result.exit_code, 0) << result.error;
    // Nine headers, one schema table, the TypeSupportPtr bridge and the nine file type
    // registry plus its index (docs/09-type-registry.md): every output of the run, in
    // emission order.
    EXPECT_NE(result.output.find("astra_idl_gen: 21 file(s) written for 9 type(s)"), std::string::npos)
        << result.output;

    // golden/idl also holds .clang-format, README.md and the "annotated" subdirectory
    // (documentation and a second fixture, not output of this input), so only the
    // generated suffixes count.
    expect_matches_golden(directory.file("out"), astra_idl_test::idl_golden_dir());
}

/// The member shape fixture: @id, @optional, a fixed size array (the "{}" default member
/// initialiser), an enumeration as a member and as a sequence element, typedefs. Its
/// golden output is what pins the FieldDescriptor::element_kind slots
/// (docs/08-type-model.md §7.1) and the array initialisation the codec relies on.
TEST(IdlGolden, WritesTheAnnotatedFixtureGoldenFilesByteForByte)
{
    astra_idl_test::TempDir directory;
    ASSERT_FALSE(directory.path().empty());
    const astra_idl_test::CommandResult result =
        run_generator_on(astra_idl_test::idl_fixture_dir() + "/annotated.idl", directory.file("out"));
    ASSERT_EQ(result.exit_code, 0) << result.error;
    EXPECT_NE(result.output.find("astra_idl_gen: 7 file(s) written for 2 type(s)"), std::string::npos)
        << result.output;

    expect_matches_golden(directory.file("out"), astra_idl_test::idl_golden_dir() + "/annotated");
}

TEST(IdlGolden, ReportsEveryTypeInDeclarationOrder)
{
    astra_idl_test::TempDir directory;
    ASSERT_FALSE(directory.path().empty());
    const astra_idl_test::CommandResult result = run_generator(directory.file("out"));
    ASSERT_EQ(result.exit_code, 0) << result.error;
    const std::vector<std::string> expected = {
        "astra_idl_gen: 21 file(s) written for 9 type(s)",
    };
    const std::vector<std::string> lines = split_lines(result.output);
    ASSERT_FALSE(lines.empty());
    EXPECT_EQ(lines.back(), expected.front());
    // One "generated" line per file, in emission order: the nine type headers in
    // declaration order first, then the schema table of status.idl and its
    // TypeSupportPtr bridge, then the nine registry files of docs/09-type-registry.md
    // in the same order, index.json last.
    EXPECT_EQ(lines.size(), 22u);
    EXPECT_EQ(lines[0], "astra_idl_gen: generated 'aos_status_msg_DeviceInfo.hpp'");
    EXPECT_EQ(lines[8], "astra_idl_gen: generated 'aos_status_msg_StatusSnapshot.hpp'");
    EXPECT_EQ(lines[9], "astra_idl_gen: generated 'status_types.cc'");
    EXPECT_EQ(lines[10], "astra_idl_gen: generated 'status_type_support.cc'");
    EXPECT_EQ(lines[11], "astra_idl_gen: generated 'types/status/aos_status_msg_DeviceInfo.json'");
    EXPECT_EQ(lines[19], "astra_idl_gen: generated 'types/status/aos_status_msg_StatusSnapshot.json'");
    EXPECT_EQ(lines[20], "astra_idl_gen: generated 'types/index.json'");
}

TEST(IdlGolden, RepeatedRunsAreByteIdentical)
{
    astra_idl_test::TempDir directory;
    ASSERT_FALSE(directory.path().empty());
    const astra_idl_test::CommandResult first = run_generator(directory.file("one"));
    ASSERT_EQ(first.exit_code, 0) << first.error;
    const astra_idl_test::CommandResult second = run_generator(directory.file("two"));
    ASSERT_EQ(second.exit_code, 0) << second.error;
    EXPECT_EQ(first.output, second.output);

    // Recursively, because the type registry lives in types/<stem>/ below the output
    // directory; a run that emitted the same tree twice must be byte identical, index
    // order included.
    const std::vector<std::string> files = list_files_recursive(directory.file("one"));
    ASSERT_FALSE(files.empty());
    EXPECT_EQ(files, list_files_recursive(directory.file("two")));
    for (const std::string& name : files)
    {
        std::string first_bytes;
        std::string second_bytes;
        ASSERT_TRUE(astra_idl_test::read_file(directory.file("one") + "/" + name, &first_bytes));
        ASSERT_TRUE(astra_idl_test::read_file(directory.file("two") + "/" + name, &second_bytes));
        EXPECT_EQ(first_bytes, second_bytes) << name;
    }
}

TEST(IdlGolden, CreatesANestedOutputDirectory)
{
    astra_idl_test::TempDir directory;
    ASSERT_FALSE(directory.path().empty());
    const astra_idl_test::CommandResult result = run_generator(directory.file("nested/deeper/out"));
    EXPECT_EQ(result.exit_code, 0) << result.error;
    EXPECT_TRUE(astra_idl_test::file_exists(directory.file("nested/deeper/out/status_types.cc")));
}

TEST(IdlGolden, RejectsAWrongInvocation)
{
    const astra_idl_test::CommandResult no_arguments =
        astra_idl_test::run_command(astra_idl_test::idl_gen_path());
    EXPECT_EQ(no_arguments.exit_code, 2);
    EXPECT_NE(no_arguments.error.find("usage: astra_idl_gen -o <out_dir>"), std::string::npos)
        << no_arguments.error;

    const astra_idl_test::CommandResult unknown_option =
        astra_idl_test::run_command(astra_idl_test::idl_gen_path() + " --nope");
    EXPECT_EQ(unknown_option.exit_code, 2);
    EXPECT_NE(unknown_option.error.find("unknown option '--nope'"), std::string::npos) << unknown_option.error;

    const astra_idl_test::CommandResult missing_value =
        astra_idl_test::run_command(astra_idl_test::idl_gen_path() + " -o");
    EXPECT_EQ(missing_value.exit_code, 2);
    EXPECT_NE(missing_value.error.find("'-o' needs a value"), std::string::npos) << missing_value.error;
}

TEST(IdlGolden, FailsOnAMissingInput)
{
    astra_idl_test::TempDir directory;
    ASSERT_FALSE(directory.path().empty());
    const astra_idl_test::CommandResult result =
        astra_idl_test::run_command(astra_idl_test::idl_gen_path() + " -o " +
                                    astra_idl_test::shell_quote(directory.file("out")) + " " +
                                    astra_idl_test::shell_quote(directory.file("missing.idl")));
    EXPECT_EQ(result.exit_code, 1);
    EXPECT_NE(result.error.find("astra_idl_gen: error:"), std::string::npos) << result.error;
    EXPECT_NE(result.error.find("missing.idl"), std::string::npos) << result.error;
}
