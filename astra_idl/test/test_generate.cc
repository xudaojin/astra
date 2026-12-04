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
#include "astra/idl/generator.hpp"

#include <google/protobuf/descriptor.pb.h>
#include <gtest/gtest.h>

#include <cstddef>
#include <set>
#include <string>
#include <vector>

#include "test_util.hpp"

namespace
{

    namespace proto = google::protobuf;

    bool write_descriptor_set(const std::string& path, const proto::FileDescriptorSet& set)
    {
        std::string bytes;
        if (!set.SerializeToString(&bytes))
        {
            return false;
        }
        return astra_idl_test::write_file(path, bytes);
    }

    bool same_content(const std::string& left, const std::string& right)
    {
        std::string left_bytes;
        std::string right_bytes;
        return astra_idl_test::read_file(left, &left_bytes) && astra_idl_test::read_file(right, &right_bytes) &&
            left_bytes == right_bytes;
    }

    proto::FileDescriptorProto* add_message_file(proto::FileDescriptorSet* set, const std::string& name)
    {
        proto::FileDescriptorProto* file = set->add_file();
        file->set_name(name);
        file->add_message_type()->set_name("Message");
        return file;
    }

    /// The descriptor of the checked in fixture, built with protoc at test time.
    bool build_fixture_descriptor(const std::string& descriptor_path)
    {
        const astra_idl_test::CommandResult result = astra_idl_test::make_descriptor_set(
            astra_idl_test::proto_dir(),
            {astra_idl_test::proto_dir() + "/vehicle_state.proto", astra_idl_test::proto_dir() + "/header.proto",
             astra_idl_test::proto_dir() + "/enum_only.proto", astra_idl_test::proto_dir() + "/no_package.proto"},
            descriptor_path);
        return result.exit_code == 0;
    }

    const std::vector<std::string>& expected_fixture_outputs()
    {
        static const std::vector<std::string> outputs = {"header.astra.hpp",        "header.astra.cc",
                                                         "no_package.astra.hpp",    "no_package.astra.cc",
                                                         "vehicle_state.astra.hpp", "vehicle_state.astra.cc"};
        return outputs;
    }

} // namespace

TEST(Generate, ProducesTheFixtureAndSkipsTheMessageFreeFile)
{
    astra_idl_test::TempDir directory;
    ASSERT_FALSE(directory.path().empty());
    const std::string descriptor = directory.file("fixture.pb");
    ASSERT_TRUE(build_fixture_descriptor(descriptor));

    const astra::idl::GenerateResult result = astra::idl::generate(descriptor, directory.file("out"));
    ASSERT_TRUE(result.ok()) << result.error;
    EXPECT_EQ(result.written, expected_fixture_outputs());
    ASSERT_EQ(result.skipped.size(), 1U);
    EXPECT_EQ(result.skipped[0].file_name, "enum_only.proto");
    EXPECT_NE(result.skipped[0].reason.find("no message definitions"), std::string::npos) << result.skipped[0].reason;

    for (const std::string& name : result.written)
    {
        EXPECT_TRUE(astra_idl_test::file_exists(directory.file("out") + "/" + name)) << name;
        EXPECT_TRUE(same_content(directory.file("out") + "/" + name, astra_idl_test::golden_dir() + "/" + name))
            << name << " differs from test/golden/" << name;
    }
    EXPECT_FALSE(astra_idl_test::file_exists(directory.file("out") + "/enum_only.astra.hpp"));
    EXPECT_FALSE(astra_idl_test::file_exists(directory.file("out") + "/enum_only.astra.cc"));
}

TEST(Generate, IsByteIdenticalAcrossRuns)
{
    astra_idl_test::TempDir directory;
    ASSERT_FALSE(directory.path().empty());
    const std::string descriptor = directory.file("fixture.pb");
    ASSERT_TRUE(build_fixture_descriptor(descriptor));

    const astra::idl::GenerateResult first = astra::idl::generate(descriptor, directory.file("one"));
    const astra::idl::GenerateResult second = astra::idl::generate(descriptor, directory.file("two"));
    ASSERT_TRUE(first.ok()) << first.error;
    ASSERT_TRUE(second.ok()) << second.error;
    EXPECT_EQ(first.written, second.written);
    for (const std::string& name : first.written)
    {
        EXPECT_TRUE(same_content(directory.file("one") + "/" + name, directory.file("two") + "/" + name)) << name;
    }
}

TEST(Generate, DeclaresNothingForGoogleFiles)
{
    astra_idl_test::TempDir directory;
    ASSERT_FALSE(directory.path().empty());
    proto::FileDescriptorSet set;
    add_message_file(&set, "google/protobuf/empty.proto");
    const std::string descriptor = directory.file("google.pb");
    ASSERT_TRUE(write_descriptor_set(descriptor, set));

    const astra::idl::GenerateResult result = astra::idl::generate(descriptor, directory.file("out"));
    ASSERT_TRUE(result.ok()) << result.error;
    EXPECT_TRUE(result.written.empty());
    EXPECT_TRUE(result.skipped.empty());
}

TEST(Generate, SkipsAFileWithoutMessages)
{
    astra_idl_test::TempDir directory;
    ASSERT_FALSE(directory.path().empty());
    proto::FileDescriptorSet set;
    proto::FileDescriptorProto* file = set.add_file();
    file->set_name("enums.proto");
    file->add_enum_type()->set_name("Color");
    file->add_service()->set_name("Ping");
    const std::string descriptor = directory.file("enums.pb");
    ASSERT_TRUE(write_descriptor_set(descriptor, set));

    const astra::idl::GenerateResult result = astra::idl::generate(descriptor, directory.file("out"));
    ASSERT_TRUE(result.ok()) << result.error;
    EXPECT_TRUE(result.written.empty());
    ASSERT_EQ(result.skipped.size(), 1U);
    EXPECT_EQ(result.skipped[0].file_name, "enums.proto");
    EXPECT_NE(result.skipped[0].reason.find("enums: 1"), std::string::npos) << result.skipped[0].reason;
    EXPECT_NE(result.skipped[0].reason.find("services: 1"), std::string::npos) << result.skipped[0].reason;
}

TEST(Generate, ReportsAMissingImport)
{
    astra_idl_test::TempDir directory;
    ASSERT_FALSE(directory.path().empty());
    proto::FileDescriptorSet set;
    proto::FileDescriptorProto* file = add_message_file(&set, "a.proto");
    file->add_dependency("missing.proto");
    const std::string descriptor = directory.file("missing.pb");
    ASSERT_TRUE(write_descriptor_set(descriptor, set));

    const astra::idl::GenerateResult result = astra::idl::generate(descriptor, directory.file("out"));
    EXPECT_FALSE(result.ok());
    EXPECT_NE(result.error.find("a.proto"), std::string::npos) << result.error;
    EXPECT_NE(result.error.find("missing.proto"), std::string::npos) << result.error;
    EXPECT_NE(result.error.find("--include_imports"), std::string::npos) << result.error;
}

TEST(Generate, RejectsTwoFilesWithTheSameOutputStem)
{
    astra_idl_test::TempDir directory;
    ASSERT_FALSE(directory.path().empty());
    proto::FileDescriptorSet set;
    add_message_file(&set, "astra/a/state.proto");
    add_message_file(&set, "astra/b/state.proto");
    const std::string descriptor = directory.file("stems.pb");
    ASSERT_TRUE(write_descriptor_set(descriptor, set));

    const astra::idl::GenerateResult result = astra::idl::generate(descriptor, directory.file("out"));
    EXPECT_FALSE(result.ok());
    EXPECT_NE(result.error.find("astra/a/state.proto"), std::string::npos) << result.error;
    EXPECT_NE(result.error.find("astra/b/state.proto"), std::string::npos) << result.error;
    EXPECT_NE(result.error.find("state.astra.*"), std::string::npos) << result.error;
}

TEST(Generate, RejectsADuplicateFileName)
{
    astra_idl_test::TempDir directory;
    ASSERT_FALSE(directory.path().empty());
    proto::FileDescriptorSet set;
    add_message_file(&set, "a.proto");
    add_message_file(&set, "a.proto");
    const std::string descriptor = directory.file("duplicate.pb");
    ASSERT_TRUE(write_descriptor_set(descriptor, set));

    const astra::idl::GenerateResult result = astra::idl::generate(descriptor, directory.file("out"));
    EXPECT_FALSE(result.ok());
    EXPECT_NE(result.error.find("appears twice"), std::string::npos) << result.error;
}

TEST(Generate, FailsOnAnUnreadableDescriptor)
{
    astra_idl_test::TempDir directory;
    ASSERT_FALSE(directory.path().empty());
    const std::string missing = directory.file("missing.pb");
    const astra::idl::GenerateResult result = astra::idl::generate(missing, directory.file("out"));
    EXPECT_FALSE(result.ok());
    EXPECT_NE(result.error.find("missing.pb"), std::string::npos) << result.error;
}

TEST(Generate, FailsOnADescriptorThatIsNotAFileDescriptorSet)
{
    astra_idl_test::TempDir directory;
    ASSERT_FALSE(directory.path().empty());
    const std::string garbage = directory.file("garbage.pb");
    ASSERT_TRUE(astra_idl_test::write_file(garbage, "this is not a descriptor set"));
    const astra::idl::GenerateResult result = astra::idl::generate(garbage, directory.file("out"));
    EXPECT_FALSE(result.ok());
    EXPECT_NE(result.error.find("FileDescriptorSet"), std::string::npos) << result.error;
}

TEST(Generate, FailsWhenTheOutputDirectoryCannotBeCreated)
{
    astra_idl_test::TempDir directory;
    ASSERT_FALSE(directory.path().empty());
    proto::FileDescriptorSet set;
    add_message_file(&set, "a.proto");
    const std::string descriptor = directory.file("a.pb");
    ASSERT_TRUE(write_descriptor_set(descriptor, set));
    const std::string blocker = directory.file("blocker");
    ASSERT_TRUE(astra_idl_test::write_file(blocker, "not a directory"));

    const astra::idl::GenerateResult result = astra::idl::generate(descriptor, blocker + "/out");
    EXPECT_FALSE(result.ok());
    EXPECT_NE(result.error.find("cannot create output directory"), std::string::npos) << result.error;
}

TEST(Generate, RejectsEmptyArguments)
{
    astra_idl_test::TempDir directory;
    ASSERT_FALSE(directory.path().empty());
    EXPECT_FALSE(astra::idl::generate("", directory.file("out")).ok());
    EXPECT_FALSE(astra::idl::generate("descriptor.pb", "").ok());
}

TEST(Generate, OutputOrderDoesNotDependOnTheDescriptorFileOrder)
{
    proto::FileDescriptorSet sorted;
    add_message_file(&sorted, "b.proto");
    add_message_file(&sorted, "a.proto");
    proto::FileDescriptorSet reversed;
    add_message_file(&reversed, "a.proto");
    add_message_file(&reversed, "b.proto");

    astra_idl_test::TempDir directory;
    ASSERT_FALSE(directory.path().empty());
    const std::string sorted_descriptor = directory.file("sorted.pb");
    const std::string reversed_descriptor = directory.file("reversed.pb");
    ASSERT_TRUE(write_descriptor_set(sorted_descriptor, sorted));
    ASSERT_TRUE(write_descriptor_set(reversed_descriptor, reversed));

    const astra::idl::GenerateResult sorted_result =
        astra::idl::generate(sorted_descriptor, directory.file("sorted_out"));
    const astra::idl::GenerateResult reversed_result =
        astra::idl::generate(reversed_descriptor, directory.file("reversed_out"));
    ASSERT_TRUE(sorted_result.ok()) << sorted_result.error;
    ASSERT_TRUE(reversed_result.ok()) << reversed_result.error;
    EXPECT_EQ(sorted_result.written,
              (std::vector<std::string>{"a.astra.hpp", "a.astra.cc", "b.astra.hpp", "b.astra.cc"}));
    EXPECT_EQ(sorted_result.written, reversed_result.written);
    for (const std::string& name : sorted_result.written)
    {
        EXPECT_TRUE(
            same_content(directory.file("sorted_out") + "/" + name, directory.file("reversed_out") + "/" + name))
            << name;
    }
}

TEST(Generate, AcceptsAnEmptyDescriptorSet)
{
    astra_idl_test::TempDir directory;
    ASSERT_FALSE(directory.path().empty());
    proto::FileDescriptorSet set;
    const std::string descriptor = directory.file("empty.pb");
    ASSERT_TRUE(write_descriptor_set(descriptor, set));
    const astra::idl::GenerateResult result = astra::idl::generate(descriptor, directory.file("out"));
    ASSERT_TRUE(result.ok()) << result.error;
    EXPECT_TRUE(result.written.empty());
    EXPECT_TRUE(result.skipped.empty());
}
