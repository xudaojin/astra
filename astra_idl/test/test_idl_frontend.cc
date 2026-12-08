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

#include <string>
#include <vector>

#include "test_util.hpp"

namespace
{

    /// idl_msgs_gen over @p files (relative to test/idl) into @p output.
    astra_idl_test::CommandResult run_generator(const std::vector<std::string>& files, const std::string& output)
    {
        std::string command = astra_idl_test::idl_gen_path() + " -o " + astra_idl_test::shell_quote(output) +
                              " -I" + astra_idl_test::shell_quote(astra_idl_test::idl_fixture_dir());
        for (const std::string& file : files)
        {
            command += " " + astra_idl_test::shell_quote(astra_idl_test::idl_fixture_dir() + "/" + file);
        }
        return astra_idl_test::run_command(command);
    }

    /// Generator output for one rejected fixture.
    astra_idl_test::CommandResult reject(const std::string& file)
    {
        astra_idl_test::TempDir directory;
        return run_generator({file}, directory.file("out"));
    }

} // namespace

TEST(IdlFrontend, RejectsMutableWithFileAndLine)
{
    const astra_idl_test::CommandResult result = reject("error/mutable.idl");
    EXPECT_EQ(result.exit_code, 1);
    EXPECT_NE(result.error.find("mutable.idl:3"), std::string::npos) << result.error;
    EXPECT_NE(result.error.find("@mutable"), std::string::npos) << result.error;
}

TEST(IdlFrontend, RejectsMapWithFileAndLine)
{
    const astra_idl_test::CommandResult result = reject("error/map.idl");
    EXPECT_EQ(result.exit_code, 1);
    EXPECT_NE(result.error.find("map.idl:4"), std::string::npos) << result.error;
    EXPECT_NE(result.error.find("map<K,V> is not supported"), std::string::npos) << result.error;
}

TEST(IdlFrontend, RejectsUnionWithFileAndLine)
{
    const astra_idl_test::CommandResult result = reject("error/union.idl");
    EXPECT_EQ(result.exit_code, 1);
    EXPECT_NE(result.error.find("union.idl:2"), std::string::npos) << result.error;
    EXPECT_NE(result.error.find("union 'demo::Choice'"), std::string::npos) << result.error;
}

TEST(IdlFrontend, RejectsASyntaxErrorWithFileAndLine)
{
    const astra_idl_test::CommandResult result = reject("error/syntax.idl");
    EXPECT_EQ(result.exit_code, 1);
    EXPECT_NE(result.error.find("syntax.idl:5"), std::string::npos) << result.error;
    EXPECT_NE(result.error.find("syntax error"), std::string::npos) << result.error;
}

TEST(IdlFrontend, RejectsAnUnresolvedInclude)
{
    const astra_idl_test::CommandResult result = reject("error/missing_include.idl");
    EXPECT_EQ(result.exit_code, 1);
    EXPECT_NE(result.error.find("missing_include.idl:1"), std::string::npos) << result.error;
    EXPECT_NE(result.error.find("does_not_exist.idl"), std::string::npos) << result.error;
}

TEST(IdlFrontend, MergesIncludedAndReopenedModulesWithoutDuplicates)
{
    astra_idl_test::TempDir directory;
    ASSERT_FALSE(directory.path().empty());
    const astra_idl_test::CommandResult result =
        run_generator({"probe_main.idl", "probe_base.idl"}, directory.file("out"));
    ASSERT_EQ(result.exit_code, 0) << result.error;
    // Two headers, two schema tables, the two TypeSupportPtr bridges of those tables, the
    // two registry files of the two types and the registry index
    // (docs/09-type-registry.md).
    EXPECT_NE(result.output.find("idl_msgs_gen: 9 file(s) written for 2 type(s)"), std::string::npos)
        << result.output;

    // Exactly one header per type, at the path of the type's IDL name: "module probe" is
    // reopened in both files, the merge must not emit probe::base::Header twice, and the
    // two headers live under one "probe" directory instead of in two flat files. "types"
    // is the registry directory of docs/09-type-registry.md; its content is asserted by
    // the type_registry test.
    const std::vector<std::string> written = astra_idl_test::list_directory(directory.file("out"));
    const std::vector<std::string> expected = {
        "probe",
        "probe_base_type_support.cc",
        "probe_base_types.cc",
        "probe_main_type_support.cc",
        "probe_main_types.cc",
        "types",
    };
    EXPECT_EQ(written, expected);

    // The nested reference is a real include, not a forward declaration.
    std::string payload_header;
    ASSERT_TRUE(astra_idl_test::read_file(directory.file("out") + "/probe/main/payload.hpp", &payload_header));
    EXPECT_NE(payload_header.find("#include \"probe/base/header.hpp\""), std::string::npos) << payload_header;
    EXPECT_NE(payload_header.find("::probe::base::Header header;"), std::string::npos) << payload_header;
    EXPECT_NE(payload_header.find("std::vector<::probe::base::Header> history;"), std::string::npos)
        << payload_header;

    // Each type is defined by the table of the file that declares it, and the member
    // of the nested struct points at that descriptor across translation units.
    std::string base_table;
    std::string main_table;
    ASSERT_TRUE(astra_idl_test::read_file(directory.file("out") + "/probe_base_types.cc", &base_table));
    ASSERT_TRUE(astra_idl_test::read_file(directory.file("out") + "/probe_main_types.cc", &main_table));
    EXPECT_NE(base_table.find("const ::astra::typesupport::TypeDescriptor Header_descriptor = {"), std::string::npos)
        << base_table;
    EXPECT_EQ(main_table.find("Header_descriptor = {"), std::string::npos) << main_table;
    EXPECT_NE(main_table.find("const ::astra::typesupport::TypeDescriptor Payload_descriptor = {"), std::string::npos)
        << main_table;
    EXPECT_NE(main_table.find("&::probe::base::Header_descriptor"), std::string::npos) << main_table;
}

TEST(IdlFrontend, GeneratesAnIncludedTypeWhenNoInputDeclaresIt)
{
    // probe_base.idl listed alone: Header comes from its own file. Listed only
    // through probe_main.idl it belongs to the including file instead, so the
    // generated code never refers to a descriptor nobody defines.
    astra_idl_test::TempDir directory;
    ASSERT_FALSE(directory.path().empty());
    const astra_idl_test::CommandResult result = run_generator({"probe_main.idl"}, directory.file("out"));
    ASSERT_EQ(result.exit_code, 0) << result.error;
    // Two headers, one schema table and its bridge, the registry file of the declared
    // Payload below types/probe_main and the index. Header has no registry file here: the
    // including file owns its descriptor (that is why the descriptor is still generated)
    // but not its declaration, and the registry of a package describes what it declares
    // (docs/09-type-registry.md §2).
    EXPECT_NE(result.output.find("idl_msgs_gen: 6 file(s) written for 2 type(s)"), std::string::npos)
        << result.output;
    std::string main_table;
    ASSERT_TRUE(astra_idl_test::read_file(directory.file("out") + "/probe_main_types.cc", &main_table));
    EXPECT_NE(main_table.find("Header_descriptor = {"), std::string::npos) << main_table;
    EXPECT_NE(main_table.find("Payload_descriptor = {"), std::string::npos) << main_table;
}

TEST(IdlFrontend, EmitsIdsOptionalArraysEnumsAndTypedefs)
{
    astra_idl_test::TempDir directory;
    ASSERT_FALSE(directory.path().empty());
    const astra_idl_test::CommandResult result = run_generator({"annotated.idl"}, directory.file("out"));
    ASSERT_EQ(result.exit_code, 0) << result.error;

    std::string header;
    std::string table;
    ASSERT_TRUE(astra_idl_test::read_file(directory.file("out") + "/demo/annotated.hpp", &header));
    ASSERT_TRUE(astra_idl_test::read_file(directory.file("out") + "/annotated_types.cc", &table));

    // docs/08-type-model.md §3 member mapping plus the two extras S1 decides:
    // std::optional for @optional and an enum class with a fixed int32 base.
    EXPECT_NE(header.find("std::optional<std::string> maybe;"), std::string::npos) << header;
    // The braces are the default member initialiser of a fixed size array: without them
    // a default initialised member (T value;) would be uninitialised memory.
    EXPECT_NE(header.find("std::array<float, 4> grid{};"), std::string::npos) << header;
    EXPECT_NE(header.find("std::vector<::demo::Color> palette;"), std::string::npos) << header;
    EXPECT_NE(header.find("::demo::Color color;"), std::string::npos) << header;
    EXPECT_NE(header.find("int32_t tagged = 0;"), std::string::npos) << header;
    EXPECT_NE(header.find("std::string tiny;"), std::string::npos) << header;
    EXPECT_NE(header.find("std::vector<int32_t> aliases;"), std::string::npos) << header;
    // No member alias of the IDL codec template: see test_idl_fields.cc for why the
    // generated header does not name astra::typesupport::TypeSupport<T>.
    EXPECT_EQ(header.find("using TypeSupport ="), std::string::npos) << header;
    // The ADL hook is emitted in the namespace of the type, next to its extern declaration
    // (docs/design/astra_typesupport.md §9.1), so TypeSupport<T> can find the table itself.
    EXPECT_NE(header.find("astra_idl_type_descriptor(const Annotated*)"), std::string::npos) << header;
    EXPECT_NE(header.find("return &Annotated_descriptor;"), std::string::npos) << header;

    std::string enum_header;
    ASSERT_TRUE(astra_idl_test::read_file(directory.file("out") + "/demo/color.hpp", &enum_header));
    EXPECT_NE(enum_header.find("enum class Color : int32_t"), std::string::npos) << enum_header;
    EXPECT_NE(enum_header.find("    RED = 0,"), std::string::npos) << enum_header;
    EXPECT_NE(enum_header.find("    BLUE = 2,"), std::string::npos) << enum_header;
    EXPECT_NE(enum_header.find("astra_idl_type_descriptor(const Color*)"), std::string::npos) << enum_header;

    // @id wins over the declaration index; without @id the index is used, which is
    // the literal rule of docs/08-type-model.md §2 (not XTypes autoid continuation).
    // The last slot is FieldDescriptor::element_kind (docs/08-type-model.md §7.1): the
    // element of a container, the kBool placeholder on every other member.
    EXPECT_NE(table.find("{\"explicit_id\", 70, ::astra::typesupport::FieldKind::kInt32, false, -1, "
                         "nullptr, nullptr, ::astra::typesupport::FieldKind::kBool}"),
              std::string::npos)
        << table;
    EXPECT_NE(table.find("{\"implicit_after\", 1, ::astra::typesupport::FieldKind::kInt32, false, -1, "
                         "nullptr, nullptr, ::astra::typesupport::FieldKind::kBool}"),
              std::string::npos)
        << table;
    EXPECT_NE(table.find("{\"maybe\", 2, ::astra::typesupport::FieldKind::kString8, true, -1, "
                         "nullptr, nullptr, ::astra::typesupport::FieldKind::kBool}"),
              std::string::npos)
        << table;
    EXPECT_NE(table.find("{\"grid\", 3, ::astra::typesupport::FieldKind::kArray, false, 4, "
                         "nullptr, nullptr, ::astra::typesupport::FieldKind::kFloat32}"),
              std::string::npos)
        << table;
    EXPECT_NE(table.find("{\"palette\", 4, ::astra::typesupport::FieldKind::kSequence, false, -1, "
                         "&::demo::Color_descriptor, nullptr, ::astra::typesupport::FieldKind::kEnum}"),
              std::string::npos)
        << table;
    EXPECT_NE(table.find("{\"tagged\", 6, ::astra::typesupport::FieldKind::kInt32, false, -1, "
                         "nullptr, nullptr, ::astra::typesupport::FieldKind::kBool}"),
              std::string::npos)
        << table;
    EXPECT_NE(table.find("{\"aliases\", 8, ::astra::typesupport::FieldKind::kSequence, false, -1, "
                         "nullptr, nullptr, ::astra::typesupport::FieldKind::kInt32}"),
              std::string::npos)
        << table;
}

TEST(IdlFrontend, RejectsTheSameInputTwice)
{
    astra_idl_test::TempDir directory;
    ASSERT_FALSE(directory.path().empty());
    const astra_idl_test::CommandResult result =
        run_generator({"probe_base.idl", "probe_base.idl"}, directory.file("out"));
    EXPECT_EQ(result.exit_code, 1);
    EXPECT_NE(result.error.find("is listed twice"), std::string::npos) << result.error;
}
