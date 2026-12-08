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

    /// True for the two suffixes idl_msgs_gen emits. The golden directory also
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

    /// idl_msgs_gen over one .idl into @p output.
    astra_idl_test::CommandResult run_generator_on(const std::string& idl, const std::string& output)
    {
        return astra_idl_test::run_command(astra_idl_test::idl_gen_path() + " -o " +
                                           astra_idl_test::shell_quote(output) + " " +
                                           astra_idl_test::shell_quote(idl));
    }

    /// idl_msgs_gen over the S0 spike input (status.idl, nine structs) into @p output.
    astra_idl_test::CommandResult run_generator(const std::string& output)
    {
        return run_generator_on(astra_idl_test::idl_status_idl(), output);
    }

    /// Every regular file below @p root, recursively, relative to it and sorted.
    ///
    /// list_directory() is one level deep, but neither of the two outputs that carry a
    /// directory is at the top: a type header lives at the path of the type's IDL name
    /// ("aos/status/msg/device_info.hpp") and the registry of docs/09-type-registry.md
    /// adds a directory per input .idl.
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

    /// The generated files of @p root, recursively, skipping a first level entry named
    /// @p skip_top: the golden directory carries human documentation next to the
    /// generator output, and its root also carries a second fixture ("annotated").
    std::vector<std::string> generated_files(const std::string& root, const std::string& skip_top)
    {
        std::vector<std::string> files;
        for (const std::string& name : list_files_recursive(root))
        {
            if (!skip_top.empty() && name.compare(0, skip_top.size() + 1, skip_top + "/") == 0)
            {
                continue;
            }
            if (is_generated_file(name))
            {
                files.push_back(name);
            }
        }
        return files;
    }

    /// Asserts that @p output holds exactly the generated files of @p golden_dir, byte
    /// for byte. The directories also carry human documentation, which is not output.
    void expect_matches_golden(const std::string& output, const std::string& golden_dir,
                               const std::string& skip_top = std::string())
    {
        const std::vector<std::string> golden = generated_files(golden_dir, skip_top);
        ASSERT_FALSE(golden.empty()) << golden_dir;
        for (const std::string& name : golden)
        {
            std::string generated;
            std::string expected;
            ASSERT_TRUE(astra_idl_test::read_file(output + "/" + name, &generated))
                << "idl_msgs_gen did not write " << name;
            ASSERT_TRUE(astra_idl_test::read_file(golden_dir + "/" + name, &expected));
            EXPECT_EQ(generated, expected) << name << " differs from " << golden_dir << "/" << name;
        }

        EXPECT_EQ(generated_files(output, std::string()), golden)
            << output << " carries a different file set than " << golden_dir;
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
    EXPECT_NE(result.output.find("idl_msgs_gen: 21 file(s) written for 9 type(s)"), std::string::npos)
        << result.output;

    // golden/idl also holds README.md and the "annotated" subdirectory (documentation and
    // a second fixture, not output of this input), so only the generated suffixes below
    // the fixture's own files count.
    expect_matches_golden(directory.file("out"), astra_idl_test::idl_golden_dir(), "annotated");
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
    EXPECT_NE(result.output.find("idl_msgs_gen: 7 file(s) written for 2 type(s)"), std::string::npos)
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
        "idl_msgs_gen: 21 file(s) written for 9 type(s)",
    };
    const std::vector<std::string> lines = split_lines(result.output);
    ASSERT_FALSE(lines.empty());
    EXPECT_EQ(lines.back(), expected.front());
    // One "generated" line per file, in emission order: the nine type headers in
    // declaration order first, then the schema table of status.idl and its
    // TypeSupportPtr bridge, then the nine registry files of docs/09-type-registry.md
    // in the same order, index.json last. A header is named by the path of its type's
    // IDL name, so the file it reports is the one a consumer includes.
    EXPECT_EQ(lines.size(), 22u);
    EXPECT_EQ(lines[0], "idl_msgs_gen: generated 'aos/status/msg/device_info.hpp'");
    EXPECT_EQ(lines[8], "idl_msgs_gen: generated 'aos/status/msg/status_snapshot.hpp'");
    EXPECT_EQ(lines[9], "idl_msgs_gen: generated 'status_types.cc'");
    EXPECT_EQ(lines[10], "idl_msgs_gen: generated 'status_type_support.cc'");
    EXPECT_EQ(lines[11], "idl_msgs_gen: generated 'types/status/aos_status_msg_DeviceInfo.json'");
    EXPECT_EQ(lines[19], "idl_msgs_gen: generated 'types/status/aos_status_msg_StatusSnapshot.json'");
    EXPECT_EQ(lines[20], "idl_msgs_gen: generated 'types/index.json'");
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
    EXPECT_NE(no_arguments.error.find("usage: idl_msgs_gen -o <out_dir>"), std::string::npos)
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

/// A build directory is generated into again, so a header this run no longer writes --
/// the type was renamed, or the rule that names the file was -- must not stay next to the
/// one it produced: the install rule copies the namespace directories as they are.
TEST(IdlGolden, RemovesTheHeadersOfAnEarlierRun)
{
    astra_idl_test::TempDir directory;
    ASSERT_FALSE(directory.path().empty());
    ASSERT_EQ(::mkdir(directory.file("out").c_str(), 0777), 0);
    ASSERT_EQ(::mkdir(directory.file("out/legacy").c_str(), 0777), 0);
    // The two names an earlier run could have written: one at the top, one below a
    // directory of its own.
    ASSERT_TRUE(astra_idl_test::write_file(directory.file("out/earlier_name.hpp"), "// stale\n"));
    ASSERT_TRUE(astra_idl_test::write_file(directory.file("out/legacy/another_name.hpp"), "// stale\n"));

    const astra_idl_test::CommandResult result = run_generator(directory.file("out"));
    ASSERT_EQ(result.exit_code, 0) << result.error;

    EXPECT_FALSE(astra_idl_test::file_exists(directory.file("out/earlier_name.hpp")));
    EXPECT_FALSE(astra_idl_test::file_exists(directory.file("out/legacy")));
    // What this run did write stays, and the schema table of the input is untouched.
    EXPECT_TRUE(astra_idl_test::file_exists(directory.file("out/aos/status/msg/device_info.hpp")));
    EXPECT_TRUE(astra_idl_test::file_exists(directory.file("out/status_types.cc")));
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
    EXPECT_NE(result.error.find("idl_msgs_gen: error:"), std::string::npos) << result.error;
    EXPECT_NE(result.error.find("missing.idl"), std::string::npos) << result.error;
}
