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
#include "astra/idl/detail/schema_hash.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <string>
#include <vector>

#include "astra/idl/detail/sha256.hpp"
#include "test_util.hpp"

namespace
{

    namespace proto = google::protobuf;

    proto::FileDescriptorProto* add_file(proto::FileDescriptorSet* set, const std::string& name,
                                         const std::vector<std::string>& dependencies = {})
    {
        proto::FileDescriptorProto* file = set->add_file();
        file->set_name(name);
        for (const std::string& dependency : dependencies)
        {
            file->add_dependency(dependency);
        }
        return file;
    }

    proto::DescriptorProto* add_message(proto::FileDescriptorProto* file, const std::string& name)
    {
        proto::DescriptorProto* message = file->add_message_type();
        message->set_name(name);
        return message;
    }

    proto::FieldDescriptorProto* add_field(proto::DescriptorProto* message, const std::string& name,
                                           proto::FieldDescriptorProto::Type type)
    {
        proto::FieldDescriptorProto* field = message->add_field();
        field->set_name(name);
        field->set_number(message->field_size());
        field->set_type(type);
        return field;
    }

    bool is_lowercase_hex_32(const std::string& hash)
    {
        if (hash.size() != astra::idl::kSchemaHashLength)
        {
            return false;
        }
        for (const char character : hash)
        {
            if (!((character >= '0' && character <= '9') || (character >= 'a' && character <= 'f')))
            {
                return false;
            }
        }
        return true;
    }

    /// Two file fixture: header.proto plus a message file that imports it.
    proto::FileDescriptorSet make_dependent_set(proto::FieldDescriptorProto::Type header_field_type,
                                                const std::string& header_field_name)
    {
        proto::FileDescriptorSet set;
        proto::FileDescriptorProto* header = add_file(&set, "header.proto");
        add_field(add_message(header, "Header"), header_field_name, header_field_type);
        proto::FileDescriptorProto* state = add_file(&set, "vehicle_state.proto", {"header.proto"});
        add_field(add_message(state, "VehicleState"), "speed_mps", proto::FieldDescriptorProto::TYPE_DOUBLE);
        return set;
    }

    bool load_descriptor_set(const std::string& path, proto::FileDescriptorSet* set)
    {
        std::string bytes;
        if (!astra_idl_test::read_file(path, &bytes))
        {
            return false;
        }
        return set->ParseFromString(bytes);
    }

    const char* const kHeaderProto = R"(syntax = "proto3";
package astra.msg.v1;
message Header {
  int64 stamp_ns = 1;
  string frame_id = 2;
}
)";

    const char* const kVehicleProto = R"(syntax = "proto3";
package astra.msg.v1;
import "header.proto";
message VehicleState {
  Header header = 1;
  double speed_mps = 2;
}
)";

    const char* const kVehicleProtoRenamedField = R"(syntax = "proto3";
package astra.msg.v1;
import "header.proto";
message VehicleState {
  Header header = 1;
  double speed_mps_v2 = 2;
}
)";

    const char* const kVehicleProtoRetypedField = R"(syntax = "proto3";
package astra.msg.v1;
import "header.proto";
message VehicleState {
  Header header = 1;
  int32 speed_mps = 2;
}
)";

    const char* const kVehicleProtoCommentOnly = R"(syntax = "proto3";
package astra.msg.v1;
// A comment that must not influence the schema hash.
import "header.proto";
message VehicleState {
  Header header = 1;  // trailing comment
  double speed_mps = 2;
}
)";

    const char* const kHeaderProtoChanged = R"(syntax = "proto3";
package astra.msg.v1;
message Header {
  int64 stamp_ns = 1;
  string frame_id = 2;
  string extra = 3;
}
)";

    /// Write the two fixture .proto files into @p directory and compile them.
    bool compile_fixture(const std::string& directory, const std::string& header_text, const std::string& vehicle_text,
                         bool include_source_info, const std::string& descriptor_path, std::string* error)
    {
        if (!astra_idl_test::write_file(directory + "/header.proto", header_text) ||
            !astra_idl_test::write_file(directory + "/vehicle_state.proto", vehicle_text))
        {
            *error = "cannot write the fixture .proto files";
            return false;
        }
        const astra_idl_test::CommandResult result =
            astra_idl_test::make_descriptor_set(directory, {directory + "/vehicle_state.proto"}, descriptor_path,
                                                include_source_info ? "--include_source_info" : "");
        if (result.exit_code != 0)
        {
            *error = "protoc failed: " + result.error;
            return false;
        }
        return true;
    }

    std::string hash_for(const proto::FileDescriptorSet& set, const std::string& file_name)
    {
        std::string hash;
        std::string error;
        if (!astra::idl::compute_schema_hash(set, file_name, &hash, &error))
        {
            return "<hash failed: " + error + ">";
        }
        return hash;
    }

    /// Three file chain: a.proto imports b.proto imports c.proto.
    proto::FileDescriptorSet make_chain_set(proto::FieldDescriptorProto::Type leaf_type)
    {
        proto::FileDescriptorSet set;
        proto::FileDescriptorProto* leaf = add_file(&set, "c.proto");
        add_field(add_message(leaf, "Leaf"), "value", leaf_type);
        proto::FileDescriptorProto* middle = add_file(&set, "b.proto", {"c.proto"});
        add_field(add_message(middle, "Middle"), "leaf", proto::FieldDescriptorProto::TYPE_MESSAGE);
        add_file(&set, "a.proto", {"b.proto"});
        return set;
    }

    std::string hash_of_vehicle_state(const std::string& descriptor_path)
    {
        proto::FileDescriptorSet set;
        if (!load_descriptor_set(descriptor_path, &set))
        {
            return "<unreadable descriptor>";
        }
        std::string hash;
        std::string error;
        if (!astra::idl::compute_schema_hash(set, "vehicle_state.proto", &hash, &error))
        {
            return "<hash failed: " + error + ">";
        }
        return hash;
    }

} // namespace

TEST(SchemaHashOrder, IsDependencyFirstAndLayerSorted)
{
    proto::FileDescriptorSet set;
    add_file(&set, "a.proto", {"c.proto", "b.proto"});
    add_file(&set, "b.proto");
    add_file(&set, "c.proto");

    std::vector<std::string> order;
    std::string error;
    ASSERT_TRUE(astra::idl::dependency_order(set, "a.proto", &order, &error)) << error;
    ASSERT_EQ(order.size(), 3U);
    EXPECT_EQ(order[0], "b.proto");
    EXPECT_EQ(order[1], "c.proto");
    EXPECT_EQ(order[2], "a.proto");
}

TEST(SchemaHashOrder, IgnoresTheDeclarationOrderInsideTheSet)
{
    proto::FileDescriptorSet ordered;
    add_file(&ordered, "b.proto");
    add_file(&ordered, "c.proto");
    add_file(&ordered, "a.proto", {"b.proto", "c.proto"});

    proto::FileDescriptorSet shuffled;
    add_file(&shuffled, "a.proto", {"b.proto", "c.proto"});
    add_file(&shuffled, "c.proto");
    add_file(&shuffled, "b.proto");

    std::vector<std::string> first;
    std::vector<std::string> second;
    std::string error;
    ASSERT_TRUE(astra::idl::dependency_order(ordered, "a.proto", &first, &error)) << error;
    ASSERT_TRUE(astra::idl::dependency_order(shuffled, "a.proto", &second, &error)) << error;
    EXPECT_EQ(first, second);

    std::string first_hash;
    std::string second_hash;
    ASSERT_TRUE(astra::idl::compute_schema_hash(ordered, "a.proto", &first_hash, &error)) << error;
    ASSERT_TRUE(astra::idl::compute_schema_hash(shuffled, "a.proto", &second_hash, &error)) << error;
    EXPECT_EQ(first_hash, second_hash);
}

TEST(SchemaHashOrder, TraversesGoogleFilesButNeverEmitsThem)
{
    proto::FileDescriptorSet set;
    proto::FileDescriptorProto* google = add_file(&set, "google/protobuf/timestamp.proto", {"x.proto"});
    add_message(google, "Timestamp");
    add_file(&set, "x.proto");
    add_file(&set, "a.proto", {"google/protobuf/timestamp.proto"});

    std::vector<std::string> order;
    std::string error;
    ASSERT_TRUE(astra::idl::dependency_order(set, "a.proto", &order, &error)) << error;
    ASSERT_EQ(order.size(), 2U);
    EXPECT_EQ(order[0], "x.proto");
    EXPECT_EQ(order[1], "a.proto");
}

TEST(SchemaHashOrder, ReportsAMissingImportWithItsLine)
{
    proto::FileDescriptorSet set;
    proto::FileDescriptorProto* file = add_file(&set, "a.proto", {"missing.proto"});
    add_message(file, "A");
    proto::SourceCodeInfo::Location* location = file->mutable_source_code_info()->add_location();
    location->add_path(3);
    location->add_path(0);
    location->add_span(6);
    location->add_span(0);
    location->add_span(0);
    location->add_span(0);

    std::vector<std::string> order;
    std::string error;
    EXPECT_FALSE(astra::idl::dependency_order(set, "a.proto", &order, &error));
    EXPECT_NE(error.find("'a.proto':7"), std::string::npos) << error;
    EXPECT_NE(error.find("missing.proto"), std::string::npos) << error;
    EXPECT_NE(error.find("--include_imports"), std::string::npos) << error;
}

TEST(SchemaHashOrder, RejectsImportCycles)
{
    proto::FileDescriptorSet set;
    add_file(&set, "a.proto", {"b.proto"});
    add_file(&set, "b.proto", {"a.proto"});

    std::vector<std::string> order;
    std::string error;
    EXPECT_FALSE(astra::idl::dependency_order(set, "a.proto", &order, &error));
    EXPECT_NE(error.find("cycle"), std::string::npos) << error;
    EXPECT_NE(error.find("a.proto"), std::string::npos) << error;
    EXPECT_NE(error.find("b.proto"), std::string::npos) << error;
}

TEST(SchemaHashOrder, RejectsAFileThatIsNotInTheSet)
{
    proto::FileDescriptorSet set;
    add_file(&set, "a.proto");
    std::vector<std::string> order;
    std::string error;
    EXPECT_FALSE(astra::idl::dependency_order(set, "nope.proto", &order, &error));
    EXPECT_NE(error.find("nope.proto"), std::string::npos) << error;
}

TEST(SchemaHash, Is32LowercaseHexCharacters)
{
    proto::FileDescriptorSet set = make_dependent_set(proto::FieldDescriptorProto::TYPE_INT64, "stamp_ns");
    std::string hash;
    std::string error;
    ASSERT_TRUE(astra::idl::compute_schema_hash(set, "vehicle_state.proto", &hash, &error)) << error;
    EXPECT_TRUE(is_lowercase_hex_32(hash)) << hash;
}

TEST(SchemaHash, IsStableForTheSameInput)
{
    proto::FileDescriptorSet set = make_dependent_set(proto::FieldDescriptorProto::TYPE_INT64, "stamp_ns");
    std::string first;
    std::string second;
    std::string error;
    ASSERT_TRUE(astra::idl::compute_schema_hash(set, "header.proto", &first, &error)) << error;
    ASSERT_TRUE(astra::idl::compute_schema_hash(set, "header.proto", &second, &error)) << error;
    EXPECT_EQ(first, second);
}

TEST(SchemaHash, IgnoresSourceCodeInfo)
{
    proto::FileDescriptorSet plain = make_dependent_set(proto::FieldDescriptorProto::TYPE_INT64, "stamp_ns");
    proto::FileDescriptorSet with_comments = plain;
    proto::SourceCodeInfo::Location* location =
        with_comments.mutable_file(0)->mutable_source_code_info()->add_location();
    location->add_path(4);
    location->add_path(0);
    location->add_span(3);
    location->add_span(0);
    location->add_span(0);
    location->add_span(0);
    with_comments.mutable_file(0)->mutable_source_code_info()->add_location()->set_leading_comments(
        "// a comment that must not be hashed");

    std::string plain_hash;
    std::string comment_hash;
    std::string error;
    ASSERT_TRUE(astra::idl::compute_schema_hash(plain, "header.proto", &plain_hash, &error)) << error;
    ASSERT_TRUE(astra::idl::compute_schema_hash(with_comments, "header.proto", &comment_hash, &error)) << error;
    EXPECT_EQ(plain_hash, comment_hash);
}

TEST(SchemaHash, IsTheHashOfADeterministicallyBuiltSet)
{
    auto make_header_file = [](proto::FileDescriptorProto* file)
    { add_field(add_message(file, "Header"), "stamp_ns", proto::FieldDescriptorProto::TYPE_INT64); };
    auto make_state_file = [](proto::FileDescriptorProto* file)
    { add_field(add_message(file, "VehicleState"), "speed_mps", proto::FieldDescriptorProto::TYPE_DOUBLE); };

    proto::FileDescriptorSet forward;
    make_header_file(add_file(&forward, "header.proto"));
    make_state_file(add_file(&forward, "vehicle_state.proto", {"header.proto"}));

    // Same content, declared in the opposite order: the hash must not change.
    proto::FileDescriptorSet reversed;
    make_state_file(add_file(&reversed, "vehicle_state.proto", {"header.proto"}));
    make_header_file(add_file(&reversed, "header.proto"));

    // Canonical payload: topological order (dependency first), one set, one
    // serialization - framing included, SourceCodeInfo already absent.
    proto::FileDescriptorSet canonical;
    *canonical.add_file() = forward.file(0);
    *canonical.add_file() = forward.file(1);
    std::string payload;
    ASSERT_TRUE(canonical.SerializeToString(&payload));
    const std::string expected = astra::idl::sha256_hex(payload).substr(0, astra::idl::kSchemaHashLength);
    EXPECT_TRUE(is_lowercase_hex_32(expected)) << expected;

    EXPECT_EQ(hash_for(forward, "vehicle_state.proto"), expected);
    EXPECT_EQ(hash_for(reversed, "vehicle_state.proto"), expected);
}

TEST(SchemaHash, ChangesWithTheFieldName)
{
    const std::string renamed =
        hash_for(make_dependent_set(proto::FieldDescriptorProto::TYPE_INT64, "stamp_ns_v2"), "vehicle_state.proto");
    const std::string original =
        hash_for(make_dependent_set(proto::FieldDescriptorProto::TYPE_INT64, "stamp_ns"), "vehicle_state.proto");
    EXPECT_TRUE(is_lowercase_hex_32(original)) << original;
    EXPECT_NE(original, renamed);
}

TEST(SchemaHash, ChangesWithTheFieldType)
{
    const std::string as_int64 =
        hash_for(make_dependent_set(proto::FieldDescriptorProto::TYPE_INT64, "stamp_ns"), "vehicle_state.proto");
    const std::string as_string =
        hash_for(make_dependent_set(proto::FieldDescriptorProto::TYPE_STRING, "stamp_ns"), "vehicle_state.proto");
    EXPECT_NE(as_int64, as_string);
}

TEST(SchemaHash, CoversTransitiveDependencies)
{
    const std::string int_leaf = hash_for(make_chain_set(proto::FieldDescriptorProto::TYPE_INT64), "a.proto");
    const std::string string_leaf = hash_for(make_chain_set(proto::FieldDescriptorProto::TYPE_STRING), "a.proto");
    EXPECT_TRUE(is_lowercase_hex_32(int_leaf)) << int_leaf;
    EXPECT_NE(int_leaf, string_leaf);
    // The middle file changes with the leaf too, which is what "transitive" means.
    EXPECT_NE(hash_for(make_chain_set(proto::FieldDescriptorProto::TYPE_INT64), "b.proto"),
              hash_for(make_chain_set(proto::FieldDescriptorProto::TYPE_STRING), "b.proto"));
}

TEST(SchemaHash, ChangesWithTheDependency)
{
    proto::FileDescriptorSet base = make_dependent_set(proto::FieldDescriptorProto::TYPE_INT64, "stamp_ns");
    proto::FileDescriptorSet changed = make_dependent_set(proto::FieldDescriptorProto::TYPE_STRING, "stamp_ns");
    std::string base_hash;
    std::string changed_hash;
    std::string error;
    ASSERT_TRUE(astra::idl::compute_schema_hash(base, "vehicle_state.proto", &base_hash, &error)) << error;
    ASSERT_TRUE(astra::idl::compute_schema_hash(changed, "vehicle_state.proto", &changed_hash, &error)) << error;
    EXPECT_NE(base_hash, changed_hash);
}

TEST(SchemaHashFromProtoc, IsStableAndIgnoresCommentsAndSourceInfo)
{
    astra_idl_test::TempDir directory;
    ASSERT_FALSE(directory.path().empty());

    std::string error;
    const std::string plain_descriptor = directory.file("plain.pb");
    const std::string source_info_descriptor = directory.file("source_info.pb");
    const std::string commented_descriptor = directory.file("commented.pb");
    const std::string renamed_descriptor = directory.file("renamed.pb");
    const std::string retyped_descriptor = directory.file("retyped.pb");
    const std::string header_changed_descriptor = directory.file("header_changed.pb");

    ASSERT_TRUE(compile_fixture(directory.path(), kHeaderProto, kVehicleProto, false, plain_descriptor, &error))
        << error;
    ASSERT_TRUE(compile_fixture(directory.path(), kHeaderProto, kVehicleProto, true, source_info_descriptor, &error))
        << error;
    ASSERT_TRUE(
        compile_fixture(directory.path(), kHeaderProto, kVehicleProtoCommentOnly, true, commented_descriptor, &error))
        << error;
    ASSERT_TRUE(
        compile_fixture(directory.path(), kHeaderProto, kVehicleProtoRenamedField, false, renamed_descriptor, &error))
        << error;
    ASSERT_TRUE(
        compile_fixture(directory.path(), kHeaderProto, kVehicleProtoRetypedField, false, retyped_descriptor, &error))
        << error;
    ASSERT_TRUE(
        compile_fixture(directory.path(), kHeaderProtoChanged, kVehicleProto, false, header_changed_descriptor, &error))
        << error;

    const std::string plain = hash_of_vehicle_state(plain_descriptor);
    EXPECT_TRUE(is_lowercase_hex_32(plain)) << plain;
    EXPECT_EQ(hash_of_vehicle_state(plain_descriptor), plain);
    EXPECT_EQ(hash_of_vehicle_state(source_info_descriptor), plain);
    EXPECT_EQ(hash_of_vehicle_state(commented_descriptor), plain);
    EXPECT_NE(hash_of_vehicle_state(renamed_descriptor), plain);
    EXPECT_NE(hash_of_vehicle_state(retyped_descriptor), plain);
    EXPECT_NE(hash_of_vehicle_state(header_changed_descriptor), plain);
}

TEST(SchemaHashFromProtoc, EqualsTheRawDescriptorSetBytesForADependencyFreeFile)
{
    // header.proto has no imports, so the canonical set is byte identical to what
    // protoc itself writes: a third party can reproduce this hash with sha256sum.
    astra_idl_test::TempDir directory;
    ASSERT_FALSE(directory.path().empty());
    const std::string header_proto = directory.file("header.proto");
    ASSERT_TRUE(astra_idl_test::write_file(header_proto, kHeaderProto));
    const std::string descriptor = directory.file("header.pb");
    const astra_idl_test::CommandResult protoc = astra_idl_test::run_command(
        astra_idl_test::protoc_path() + " --descriptor_set_out=" + astra_idl_test::shell_quote(descriptor) + " -I " +
        astra_idl_test::shell_quote(directory.path()) + " " + astra_idl_test::shell_quote(header_proto));
    ASSERT_EQ(protoc.exit_code, 0) << protoc.error;

    proto::FileDescriptorSet set;
    ASSERT_TRUE(load_descriptor_set(descriptor, &set));
    std::string raw;
    ASSERT_TRUE(astra_idl_test::read_file(descriptor, &raw));
    const std::string expected = astra::idl::sha256_hex(raw).substr(0, astra::idl::kSchemaHashLength);
    EXPECT_EQ(hash_for(set, "header.proto"), expected);
}

TEST(SchemaHashFromProtoc, OrdersTheImportBeforeTheDependingFile)
{
    astra_idl_test::TempDir directory;
    ASSERT_FALSE(directory.path().empty());
    const std::string descriptor = directory.file("vehicle_state.pb");
    std::string error;
    ASSERT_TRUE(compile_fixture(directory.path(), kHeaderProto, kVehicleProto, false, descriptor, &error)) << error;

    proto::FileDescriptorSet set;
    ASSERT_TRUE(load_descriptor_set(descriptor, &set));
    std::vector<std::string> order;
    ASSERT_TRUE(astra::idl::dependency_order(set, "vehicle_state.proto", &order, &error)) << error;
    ASSERT_EQ(order.size(), 2U);
    EXPECT_EQ(order[0], "header.proto");
    EXPECT_EQ(order[1], "vehicle_state.proto");
}
