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
// The YAML-subset loader: what it accepts, and that every unsupported construct
// is a located error instead of a silent skip
// (docs/design/astra_parameters.md §3.8, §7.1).

#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <vector>

#include "astra/parameters/parameter_server.hpp"
#include "parameter_test_support.hpp"

namespace
{

    using astra::parameters::ParameterDescriptor;
    using astra::parameters::ParameterServer;
    using astra::parameters::ParameterType;
    using astra::parameters::ParameterValue;
    using astra_parameters_test::TempDirectory;
    using astra_parameters_test::TempFile;

    TEST(ParameterFile, LoadsTheSupportedScalarForms)
    {
        ParameterServer server;
        server.declare_parameter<bool>("flag", false);
        server.declare_parameter<std::int64_t>("count", 0);
        server.declare_parameter<double>("speed", 0.0);
        server.declare_parameter<std::string>("mode", std::string());
        server.declare_parameter<std::string>("note", std::string());
        server.declare_parameter<std::string>("empty", "x");
        server.declare_parameter<std::string>("literal_hash", std::string());
        server.declare_parameter<std::string>("trailing_hash", std::string());
        server.declare_parameter<double>("half", 0.0);
        server.declare_parameter<double>("whole", 0.0);
        server.declare_parameter<double>("exp", 0.0);

        const TempFile file(R"yaml(# vehicle parameters
flag: true

count: -42
speed: 30.5
half: .5
whole: 5.
exp: 1e3
mode: auto drive
note: "quoted: # value"
empty: ''
literal_hash: a#b
trailing_hash: a #b
  # an indented comment is still a comment
)yaml");

        std::string error;
        ASSERT_TRUE(server.load_from_file(file.path(), &error)) << error;
        EXPECT_TRUE(error.empty());
        EXPECT_TRUE(server.get_parameter<bool>("flag"));
        EXPECT_EQ(server.get_parameter<std::int64_t>("count"), -42);
        EXPECT_DOUBLE_EQ(server.get_parameter<double>("speed"), 30.5);
        EXPECT_DOUBLE_EQ(server.get_parameter<double>("half"), 0.5);
        EXPECT_DOUBLE_EQ(server.get_parameter<double>("whole"), 5.0);
        EXPECT_DOUBLE_EQ(server.get_parameter<double>("exp"), 1000.0);
        EXPECT_EQ(server.get_parameter<std::string>("mode"), "auto drive");
        EXPECT_EQ(server.get_parameter<std::string>("note"), "quoted: # value");
        EXPECT_EQ(server.get_parameter<std::string>("empty"), "");
        EXPECT_EQ(server.get_parameter<std::string>("literal_hash"), "a#b");
        EXPECT_EQ(server.get_parameter<std::string>("trailing_hash"), "a");

        // The declared type never changes: the file only supplies values.
        EXPECT_EQ(server.get_parameter_value("count").type(), ParameterType::kInt64);
        EXPECT_EQ(server.get_parameter_value("speed").type(), ParameterType::kDouble);
    }

    TEST(ParameterFile, AcceptsCrLfBomAndEmptyFiles)
    {
        ParameterServer server;
        server.declare_parameter<std::int64_t>("count", 0);
        server.declare_parameter<double>("speed", 0.0);

        const TempFile crlf("count: 5\r\n\r\n# comment\r\nspeed: 2.5\r\n");
        std::string error;
        ASSERT_TRUE(server.load_from_file(crlf.path(), &error)) << error;
        EXPECT_EQ(server.get_parameter<std::int64_t>("count"), 5);
        EXPECT_DOUBLE_EQ(server.get_parameter<double>("speed"), 2.5);

        // Adjacent literals: "¿c" would otherwise be read as one (greedy) escape.
        const TempFile bom("\xEF\xBB\xBF"
                           "count: 6\n");
        ASSERT_TRUE(server.load_from_file(bom.path(), &error)) << error;
        EXPECT_EQ(server.get_parameter<std::int64_t>("count"), 6);

        const TempFile empty("");
        EXPECT_TRUE(server.load_from_file(empty.path(), &error));
        EXPECT_TRUE(error.empty());
        EXPECT_EQ(server.get_parameter<std::int64_t>("count"), 6);
    }

    TEST(ParameterFile, UndeclaredNamesAreAllListedAndNothingIsApplied)
    {
        ParameterServer server;
        server.declare_parameter<std::int64_t>("count", 1);
        server.declare_parameter<std::string>("mode", std::string("auto"));

        const TempFile file(R"yaml(count: 99
mystery: 1
mode: manual
other: 2)yaml");
        std::string error;
        EXPECT_FALSE(server.load_from_file(file.path(), &error));
        EXPECT_NE(error.find("mystery"), std::string::npos) << error;
        EXPECT_NE(error.find("other"), std::string::npos) << error;
        EXPECT_NE(error.find("not declared"), std::string::npos) << error;
        // Neither the known count nor the known mode changed.
        EXPECT_EQ(server.get_parameter<std::int64_t>("count"), 1);
        EXPECT_EQ(server.get_parameter<std::string>("mode"), "auto");
    }

    TEST(ParameterFile, TypeMismatchIsAnErrorAndKeepsTheOldValue)
    {
        ParameterServer server;
        server.declare_parameter<double>("speed", 1.0);

        const TempFile integer("speed: 30\n");
        std::string error;
        EXPECT_FALSE(server.load_from_file(integer.path(), &error));
        EXPECT_NE(error.find("declared as double"), std::string::npos) << error;
        EXPECT_NE(error.find("int64"), std::string::npos) << error;
        EXPECT_DOUBLE_EQ(server.get_parameter<double>("speed"), 1.0);

        const TempFile boolean("speed: false\n");
        EXPECT_FALSE(server.load_from_file(boolean.path(), &error));
        EXPECT_NE(error.find("bool"), std::string::npos) << error;
        EXPECT_DOUBLE_EQ(server.get_parameter<double>("speed"), 1.0);
    }

    TEST(ParameterFile, ReadOnlyParameterRejectsTheFile)
    {
        ParameterServer server;
        ParameterDescriptor descriptor;
        descriptor.type = ParameterType::kDouble;
        descriptor.read_only = true;
        server.declare_parameter("speed", 1.0, descriptor);

        const TempFile file("speed: 2.0\n");
        std::string error;
        EXPECT_FALSE(server.load_from_file(file.path(), &error));
        EXPECT_NE(error.find("read-only"), std::string::npos) << error;
        EXPECT_DOUBLE_EQ(server.get_parameter<double>("speed"), 1.0);
    }

    TEST(ParameterFile, CallbackVetoAppliesToTheWholeFile)
    {
        ParameterServer server;
        server.declare_parameter<std::int64_t>("a", 1);
        server.declare_parameter<std::int64_t>("b", 2);
        server.add_on_set_parameters_callback(
            [](const std::vector<ParameterValue>& values)
            {
                for (const ParameterValue& value : values)
                {
                    if (value.as_int64() == 999)
                    {
                        return astra::parameters::SetResult{false, "999 is forbidden"};
                    }
                }
                return astra::parameters::SetResult{true, std::string()};
            });

        const TempFile file("a: 10\nb: 999\n");
        std::string error;
        EXPECT_FALSE(server.load_from_file(file.path(), &error));
        EXPECT_NE(error.find("999 is forbidden"), std::string::npos) << error;
        EXPECT_EQ(server.get_parameter<std::int64_t>("a"), 1);
        EXPECT_EQ(server.get_parameter<std::int64_t>("b"), 2);
    }

    TEST(ParameterFile, QuotedStringsSupportEscapesAndEmbeddedHashes)
    {
        ParameterServer server;
        server.declare_parameter<std::string>("note", std::string());
        server.declare_parameter<std::string>("single", std::string());

        const TempFile file(R"yaml(note: "line 1\nline 2"
single: 'it''s # fine')yaml");
        std::string error;
        ASSERT_TRUE(server.load_from_file(file.path(), &error)) << error;
        EXPECT_EQ(server.get_parameter<std::string>("note"), "line 1\nline 2");
        EXPECT_EQ(server.get_parameter<std::string>("single"), "it's # fine");
    }

    TEST(ParameterFile, MissingFilesAndNonRegularFilesAreReported)
    {
        ParameterServer server;
        std::string error;
        EXPECT_FALSE(server.load_from_file(TempDirectory() + "/does_not_exist.yaml", &error));
        EXPECT_NE(error.find("does_not_exist.yaml"), std::string::npos) << error;

        EXPECT_FALSE(server.load_from_file(TempDirectory(), &error));
        EXPECT_NE(error.find("not a regular file"), std::string::npos) << error;
    }

    TEST(ParameterFile, NullErrorPointerIsAccepted)
    {
        ParameterServer server;
        const TempFile file("no_colon_here\n");
        EXPECT_FALSE(server.load_from_file(file.path(), nullptr));
    }

    TEST(ParameterFile, EveryUnsupportedConstructIsALocatedError)
    {
        struct Case
        {
            const char* name;
            const char* contents;
            const char* fragment;
            const char* line_marker;
        };
        const Case cases[] = {
            {"nested mapping", "count: 1\n  child: 2\n", "unexpected indentation", ":2:"},
            {"tab indentation", "count: 1\n\tchild: 2\n", "unexpected indentation", ":2:"},
            {"sequence", "- item\n", "sequence entries", ":1:"},
            {"flow list", "gears: [1, 2]\n", "flow collections", ":1:"},
            {"flow map", "gears: {a: 1}\n", "flow collections", ":1:"},
            {"anchor", "note: &anchor value\n", "anchors and aliases", ":1:"},
            {"alias", "note: *alias\n", "anchors and aliases", ":1:"},
            {"tag", "note: !tag value\n", "tags (!)", ":1:"},
            {"block scalar", "note: |\n", "block scalars", ":1:"},
            {"document marker", "---\ncount: 1\n", "document markers", ":1:"},
            {"duplicate key", "count: 1\ncount: 2\n", "duplicate key", ":2:"},
            {"no colon", "count 1\n", "expected 'key: value'", ":1:"},
            {"empty value", "note:\n", "has no value", ":1:"},
            {"value only a comment", "note: # nothing\n", "has no value", ":1:"},
            {"inline mapping", "note: a: b\n", "inline mappings", ":1:"},
            {"unexpected characters", "note: \"a\" junk\n", "unexpected characters", ":1:"},
            {"unterminated double quote", "note: \"abc\n", "unterminated double-quoted", ":1:"},
            {"unterminated single quote", "note: 'abc\n", "unterminated single-quoted", ":1:"},
            {"unknown escape", "note: \"a\\qb\"\n", "unsupported escape", ":1:"},
            {"integer overflow", "count: 99999999999999999999\n", "outside the int64 range", ":1:"},
            {"double overflow", "speed: 1e999\n", "outside the double range", ":1:"},
            {"yaml bool word", "flag: yes\n", "unsupported YAML scalar", ":1:"},
            {"yaml null", "count: ~\n", "unsupported YAML scalar", ":1:"},
            {"quoted key", "\"count\": 1\n", "indicator", ":1:"},
        };

        for (const Case& test : cases)
        {
            SCOPED_TRACE(test.name);
            ParameterServer server;
            const TempFile file(test.contents);
            std::string error;
            EXPECT_FALSE(server.load_from_file(file.path(), &error));
            EXPECT_NE(error.find(test.fragment), std::string::npos) << error;
            EXPECT_NE(error.find(test.line_marker), std::string::npos) << error;
        }
    }

} // namespace
