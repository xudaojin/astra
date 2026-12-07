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
// The type registry of docs/09-type-registry.md: astra_idl_gen writes it out of the
// same TypeModel the C++ types and the schema tables come from, and this translation
// unit pins the frozen JSON layout against that model. MatchesTheCompiledSchemaTable
// closes the loop: the JSON projection and the compiled TypeDescriptor of one .idl
// have to agree member by member, so the two projections cannot drift apart.

#include <gtest/gtest.h>

#include <cctype>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "aos_status_msg_DeviceInfo.hpp"
#include "aos_status_msg_StatusSnapshot.hpp"
#include "astra/idl/detail/sha256.hpp"
#include "astra/idl/idl_generator.hpp"
#include "astra/idl/idl_type_descriptor.hpp"
#include "test_util.hpp"

namespace
{

    namespace typesupport = astra::typesupport;

#ifdef ASTRA_IDL_TEST_STATUS_EXAMPLE_IDL
    std::string status_example_idl() { return ASTRA_IDL_TEST_STATUS_EXAMPLE_IDL; }
#endif

    // --- a minimal JSON reader --------------------------------------------------
    //
    // The registry is generator output: it holds objects, arrays, strings, integers,
    // booleans and nothing else. A reader that rejects everything else is what makes
    // "the emitted document is well formed and uses only these shapes" an assertion,
    // so the tests below do not need a second JSON library.

    struct Json
    {
        enum class Kind
        {
            kObject,
            kArray,
            kString,
            kNumber,
            kBool,
            kNull
        };

        Kind kind = Kind::kNull;
        std::string text;                 ///< kString
        long long number = 0;             ///< kNumber
        bool boolean = false;             ///< kBool
        std::map<std::string, Json> object; ///< kObject
        std::vector<Json> array;          ///< kArray
    };

    bool fail(std::string* error, const std::string& message)
    {
        *error = message;
        return false;
    }

    bool parse_value(const std::string& text, std::size_t* position, Json* value, std::string* error);

    void skip_space(const std::string& text, std::size_t* position)
    {
        while (*position < text.size() && std::isspace(static_cast<unsigned char>(text[*position])) != 0)
        {
            ++*position;
        }
    }

    bool parse_string(const std::string& text, std::size_t* position, std::string* value, std::string* error)
    {
        if (*position >= text.size() || text[*position] != '"')
        {
            return fail(error, "expected a string at offset " + std::to_string(*position));
        }
        ++*position;
        value->clear();
        while (*position < text.size())
        {
            const char character = text[(*position)++];
            if (character == '"')
            {
                return true;
            }
            if (character != '\\')
            {
                value->push_back(character);
                continue;
            }
            if (*position >= text.size())
            {
                return fail(error, "unterminated escape");
            }
            const char escaped = text[(*position)++];
            switch (escaped)
            {
            case '"':
            case '\\':
            case '/':
                value->push_back(escaped);
                break;
            case 'b':
                value->push_back('\b');
                break;
            case 'f':
                value->push_back('\f');
                break;
            case 'n':
                value->push_back('\n');
                break;
            case 'r':
                value->push_back('\r');
                break;
            case 't':
                value->push_back('\t');
                break;
            case 'u':
            {
                if (*position + 4 > text.size())
                {
                    return fail(error, "truncated universal escape");
                }
                const std::string digits = text.substr(*position, 4);
                *position += 4;
                const long code = std::strtol(digits.c_str(), nullptr, 16);
                if (code < 0x80)
                {
                    value->push_back(static_cast<char>(code));
                }
                else
                {
                    return fail(error, "the registry has no non ASCII string: " + digits);
                }
                break;
            }
            default:
                return fail(error, std::string("unknown escape ") + escaped);
            }
        }
        return fail(error, "unterminated string");
    }

    bool parse_object(const std::string& text, std::size_t* position, Json* value, std::string* error)
    {
        ++*position;
        value->kind = Json::Kind::kObject;
        skip_space(text, position);
        if (*position < text.size() && text[*position] == '}')
        {
            ++*position;
            return true;
        }
        while (true)
        {
            skip_space(text, position);
            std::string key;
            if (!parse_string(text, position, &key, error))
            {
                return false;
            }
            skip_space(text, position);
            if (*position >= text.size() || text[*position] != ':')
            {
                return fail(error, "expected ':' after '" + key + "'");
            }
            ++*position;
            Json member;
            if (!parse_value(text, position, &member, error))
            {
                return false;
            }
            value->object.emplace(std::move(key), std::move(member));
            skip_space(text, position);
            if (*position >= text.size())
            {
                return fail(error, "unterminated object");
            }
            if (text[*position] == ',')
            {
                ++*position;
                continue;
            }
            if (text[*position] == '}')
            {
                ++*position;
                return true;
            }
            return fail(error, "expected ',' or '}' in an object");
        }
    }

    bool parse_array(const std::string& text, std::size_t* position, Json* value, std::string* error)
    {
        ++*position;
        value->kind = Json::Kind::kArray;
        skip_space(text, position);
        if (*position < text.size() && text[*position] == ']')
        {
            ++*position;
            return true;
        }
        while (true)
        {
            Json element;
            if (!parse_value(text, position, &element, error))
            {
                return false;
            }
            value->array.push_back(std::move(element));
            skip_space(text, position);
            if (*position >= text.size())
            {
                return fail(error, "unterminated array");
            }
            if (text[*position] == ',')
            {
                ++*position;
                continue;
            }
            if (text[*position] == ']')
            {
                ++*position;
                return true;
            }
            return fail(error, "expected ',' or ']' in an array");
        }
    }

    bool parse_number(const std::string& text, std::size_t* position, Json* value, std::string* error)
    {
        const std::size_t begin = *position;
        if (*position < text.size() && text[*position] == '-')
        {
            ++*position;
        }
        while (*position < text.size() && std::isdigit(static_cast<unsigned char>(text[*position])) != 0)
        {
            ++*position;
        }
        if (*position == begin)
        {
            return fail(error, "expected a number at offset " + std::to_string(begin));
        }
        if (*position < text.size() && (text[*position] == '.' || text[*position] == 'e' || text[*position] == 'E'))
        {
            return fail(error, "the registry only carries integers");
        }
        value->kind = Json::Kind::kNumber;
        value->number = std::strtoll(text.substr(begin, *position - begin).c_str(), nullptr, 10);
        return true;
    }

    bool parse_literal(const std::string& text, std::size_t* position, const std::string& literal, Json* value,
                       std::string* error)
    {
        if (text.compare(*position, literal.size(), literal) != 0)
        {
            return fail(error, "expected '" + literal + "' at offset " + std::to_string(*position));
        }
        *position += literal.size();
        value->kind = literal == "null" ? Json::Kind::kNull : Json::Kind::kBool;
        value->boolean = literal == "true";
        return true;
    }

    bool parse_value(const std::string& text, std::size_t* position, Json* value, std::string* error)
    {
        skip_space(text, position);
        if (*position >= text.size())
        {
            return fail(error, "unexpected end of document");
        }
        switch (text[*position])
        {
        case '{':
            return parse_object(text, position, value, error);
        case '[':
            return parse_array(text, position, value, error);
        case '"':
            value->kind = Json::Kind::kString;
            return parse_string(text, position, &value->text, error);
        case 't':
            return parse_literal(text, position, "true", value, error);
        case 'f':
            return parse_literal(text, position, "false", value, error);
        case 'n':
            return parse_literal(text, position, "null", value, error);
        default:
            return parse_number(text, position, value, error);
        }
    }

    /// @p path as a JSON document; a well formed registry parses without leftovers.
    bool load_json(const std::string& path, Json* value, std::string* error)
    {
        std::string text;
        if (!astra_idl_test::read_file(path, &text))
        {
            *error = "cannot read '" + path + "'";
            return false;
        }
        std::size_t position = 0;
        if (!parse_value(text, &position, value, error))
        {
            *error = path + ": " + *error;
            return false;
        }
        skip_space(text, &position);
        if (position != text.size())
        {
            *error = path + ": trailing bytes after the document";
            return false;
        }
        return true;
    }

    /// Member @p key of @p object, or nullptr (and a failure at the call site).
    const Json* find(const Json& object, const std::string& key)
    {
        const auto found = object.object.find(key);
        return found == object.object.end() ? nullptr : &found->second;
    }

    /// astra_idl_gen over every .idl of @p idls into @p output: one package, several
    /// input files, which is the shape the package boundary of the registry is about.
    astra_idl_test::CommandResult run_generator_on_all(const std::vector<std::string>& idls,
                                                       const std::string& output)
    {
        std::string command = astra_idl_test::idl_gen_path() + " -o " + astra_idl_test::shell_quote(output);
        for (const std::string& idl : idls)
        {
            command += " " + astra_idl_test::shell_quote(idl);
        }
        return astra_idl_test::run_command(command);
    }

    /// astra_idl_gen over one .idl into @p output.
    astra_idl_test::CommandResult run_generator_on(const std::string& idl, const std::string& output)
    {
        return run_generator_on_all({idl}, output);
    }

    /// One member of "fields" exactly as docs/09-type-registry.md §3 spells it: a
    /// nullptr @c type / @c element_kind means the key is absent from the document.
    struct ExpectedField
    {
        const char* name;
        long long id;
        const char* kind;
        const char* type;
        const char* element_kind;
        long long bound;
        bool optional;
    };

    void expect_string(const Json& value, const char* expected, const std::string& what)
    {
        ASSERT_EQ(value.kind, Json::Kind::kString) << what;
        EXPECT_EQ(value.text, expected) << what;
    }

    void expect_field(const Json& field, const ExpectedField& expected)
    {
        ASSERT_EQ(field.kind, Json::Kind::kObject);
        const std::string what = std::string("field '") + expected.name + "'";

        const Json* name = find(field, "name");
        ASSERT_NE(name, nullptr) << what;
        expect_string(*name, expected.name, what + " name");

        const Json* id = find(field, "id");
        ASSERT_NE(id, nullptr) << what;
        ASSERT_EQ(id->kind, Json::Kind::kNumber) << what;
        EXPECT_EQ(id->number, expected.id) << what;

        const Json* kind = find(field, "kind");
        ASSERT_NE(kind, nullptr) << what;
        expect_string(*kind, expected.kind, what + " kind");

        const Json* type = find(field, "type");
        if (expected.type == nullptr)
        {
            EXPECT_EQ(type, nullptr) << what << " carries no reference type";
        }
        else
        {
            ASSERT_NE(type, nullptr) << what;
            expect_string(*type, expected.type, what + " type");
        }

        const Json* element_kind = find(field, "element_kind");
        if (expected.element_kind == nullptr)
        {
            EXPECT_EQ(element_kind, nullptr) << what << " is not a container";
            EXPECT_EQ(find(field, "bound"), nullptr) << what << " is not a container";
        }
        else
        {
            ASSERT_NE(element_kind, nullptr) << what;
            expect_string(*element_kind, expected.element_kind, what + " element_kind");
            const Json* bound = find(field, "bound");
            ASSERT_NE(bound, nullptr) << what;
            ASSERT_EQ(bound->kind, Json::Kind::kNumber) << what;
            EXPECT_EQ(bound->number, expected.bound) << what;
        }

        const Json* optional = find(field, "optional");
        if (expected.optional)
        {
            ASSERT_NE(optional, nullptr) << what;
            EXPECT_EQ(optional->kind, Json::Kind::kBool) << what;
            EXPECT_TRUE(optional->boolean) << what;
        }
        else
        {
            EXPECT_EQ(optional, nullptr) << what << " omits a false optional";
        }
    }

    /// Every member of a "fields" array, in declaration order.
    std::vector<const Json*> fields_of(const Json& type)
    {
        std::vector<const Json*> fields;
        const Json* array = find(type, "fields");
        if (array == nullptr || array->kind != Json::Kind::kArray)
        {
            return fields;
        }
        for (const Json& field : array->array)
        {
            fields.push_back(&field);
        }
        return fields;
    }

    /// Kind token of the schema table entry that matches one JSON kind; nullptr for a
    /// kind these fixtures do not exercise (extend the table when one shows up).
    const char* kind_token(typesupport::FieldKind kind)
    {
        switch (kind)
        {
        case typesupport::FieldKind::kBool:
            return "bool";
        case typesupport::FieldKind::kInt32:
            return "int32";
        case typesupport::FieldKind::kInt64:
            return "int64";
        case typesupport::FieldKind::kFloat32:
            return "float32";
        case typesupport::FieldKind::kFloat64:
            return "float64";
        case typesupport::FieldKind::kString8:
            return "string";
        case typesupport::FieldKind::kEnum:
            return "enum";
        case typesupport::FieldKind::kStruct:
            return "struct";
        case typesupport::FieldKind::kSequence:
            return "sequence";
        case typesupport::FieldKind::kArray:
            return "array";
        default:
            return nullptr;
        }
    }

    /// @p document with the value of its top level "idl_file" field emptied.
    ///
    /// That is the exact text the generator hashes: render_type_document(type, "") is the
    /// installed document with one value blanked, so recomputing the digest from the JSON on
    /// disk is a check of the real projection instead of a second copy of the generator.
    /// The document is rendered one field per line with two spaces of indentation and no
    /// escape in a file name, so the value is the run of bytes between two quotes.
    std::string document_without_idl_file(const std::string& document)
    {
        const std::string key = "  \"idl_file\": \"";
        const std::size_t begin = document.find(key);
        if (begin == std::string::npos)
        {
            return std::string();
        }
        const std::size_t value_begin = begin + key.size();
        const std::size_t value_end = document.find('"', value_begin);
        if (value_end == std::string::npos)
        {
            return std::string();
        }
        std::string hashed = document;
        hashed.replace(value_begin, value_end - value_begin, std::string());
        return hashed;
    }

    /// The __astra_schema_hash__ of the Python class @p class_marker opens, or "".
    std::string python_schema_hash(const std::string& module, const std::string& class_marker)
    {
        const std::string attribute = "__astra_schema_hash__ = ";
        const std::size_t class_begin = module.find(class_marker);
        if (class_begin == std::string::npos)
        {
            return std::string();
        }
        const std::size_t attribute_begin = module.find(attribute, class_begin);
        if (attribute_begin == std::string::npos)
        {
            return std::string();
        }
        // python_string() renders a single quoted literal, but a class attribute of this
        // shape is quoted one way or the other depending on the renderer's taste: accept
        // both instead of pinning a detail the hash does not depend on.
        const std::size_t quote = attribute_begin + attribute.size();
        if (quote >= module.size() || (module[quote] != '"' && module[quote] != '\''))
        {
            return std::string();
        }
        const std::size_t end = module.find(module[quote], quote + 1);
        if (end == std::string::npos)
        {
            return std::string();
        }
        return module.substr(quote + 1, end - quote - 1);
    }

} // namespace

/// docs/09-type-registry.md §2: index.json maps every type of the run to its file,
/// relative to the registry directory.
TEST(TypeRegistry, IndexListsEveryTypeWithItsPath)
{
    astra_idl_test::TempDir directory;
    ASSERT_FALSE(directory.path().empty());
    const astra_idl_test::CommandResult result = run_generator_on(status_example_idl(), directory.file("out"));
    ASSERT_EQ(result.exit_code, 0) << result.error;

    Json index;
    std::string error;
    const std::string index_path = directory.file("out") + "/types/index.json";
    ASSERT_TRUE(load_json(index_path, &index, &error)) << error;

    const Json* version = find(index, "schema_version");
    ASSERT_NE(version, nullptr);
    ASSERT_EQ(version->kind, Json::Kind::kNumber);
    EXPECT_EQ(version->number, 1);

    const Json* types = find(index, "types");
    ASSERT_NE(types, nullptr);
    ASSERT_EQ(types->kind, Json::Kind::kObject);
    EXPECT_EQ(types->object.size(), 9u);

    const std::vector<std::pair<std::string, std::string>> expected = {
        {"aos::status::msg::DeviceInfo", "status/aos_status_msg_DeviceInfo.json"},
        {"aos::status::msg::DiskInfo", "status/aos_status_msg_DiskInfo.json"},
        {"aos::status::msg::DiskInfoList", "status/aos_status_msg_DiskInfoList.json"},
        {"aos::status::msg::GpuInfo", "status/aos_status_msg_GpuInfo.json"},
        {"aos::status::msg::LoadInfo", "status/aos_status_msg_LoadInfo.json"},
        {"aos::status::msg::MemoryInfo", "status/aos_status_msg_MemoryInfo.json"},
        {"aos::status::msg::NetworkInfo", "status/aos_status_msg_NetworkInfo.json"},
        {"aos::status::msg::NetworkInfoList", "status/aos_status_msg_NetworkInfoList.json"},
        {"aos::status::msg::StatusSnapshot", "status/aos_status_msg_StatusSnapshot.json"},
    };
    for (const auto& entry : expected)
    {
        const Json* path = find(*types, entry.first);
        ASSERT_NE(path, nullptr) << entry.first;
        expect_string(*path, entry.second.c_str(), entry.first);
        // The index is only useful if the file it names is there.
        EXPECT_TRUE(astra_idl_test::file_exists(directory.file("out") + "/types/" + entry.second))
            << entry.second;
    }
}

/// docs/09-type-registry.md §2: one registry per message package, cut along the
/// declaration. A type that a run only pulls in through #include is left to the registry of
/// the package that declares it, so a reader merges packages instead of finding one type
/// described twice.
TEST(TypeRegistry, ListsOnlyTheTypesTheInputsDeclare)
{
    const std::string fixture = astra_idl_test::idl_fixture_dir();

    // One input that #includes a second file: this run declares Payload and only imports
    // Header.
    astra_idl_test::TempDir imported;
    ASSERT_FALSE(imported.path().empty());
    const astra_idl_test::CommandResult imported_run =
        run_generator_on(fixture + "/probe_main.idl", imported.file("out"));
    ASSERT_EQ(imported_run.exit_code, 0) << imported_run.error;

    Json index;
    std::string error;
    ASSERT_TRUE(load_json(imported.file("out") + "/types/index.json", &index, &error)) << error;
    const Json* types = find(index, "types");
    ASSERT_NE(types, nullptr);
    ASSERT_EQ(types->object.size(), 1u) << "the registry of a package describes what it declares";
    const Json* payload = find(*types, "probe::main::Payload");
    ASSERT_NE(payload, nullptr);
    expect_string(*payload, "probe_main/probe_main_Payload.json", "probe::main::Payload");
    EXPECT_EQ(find(*types, "probe::base::Header"), nullptr)
        << "the imported type belongs to the registry of the package that declares it";
    EXPECT_FALSE(astra_idl_test::file_exists(imported.file("out") + "/types/probe_base"))
        << "no directory of the imported package either";

    // Nothing else is cut: the header and the schema table of the importing input still
    // carry the imported type, which is what keeps a cross package member compiling and
    // decoding with the very same codec.
    EXPECT_TRUE(astra_idl_test::file_exists(imported.file("out") + "/probe_base_Header.hpp"));
    std::string imported_table;
    ASSERT_TRUE(astra_idl_test::read_file(imported.file("out") + "/probe_main_types.cc", &imported_table));
    EXPECT_NE(imported_table.find("Header_descriptor = {"), std::string::npos) << imported_table;

    // Both files listed as inputs: each one declares its type, so both are described, each
    // below the directory of the file that declares it.
    astra_idl_test::TempDir declared;
    ASSERT_FALSE(declared.path().empty());
    const astra_idl_test::CommandResult declared_run = run_generator_on_all(
        {fixture + "/probe_main.idl", fixture + "/probe_base.idl"}, declared.file("out"));
    ASSERT_EQ(declared_run.exit_code, 0) << declared_run.error;

    Json both;
    ASSERT_TRUE(load_json(declared.file("out") + "/types/index.json", &both, &error)) << error;
    const Json* both_types = find(both, "types");
    ASSERT_NE(both_types, nullptr);
    ASSERT_EQ(both_types->object.size(), 2u);
    const Json* header = find(*both_types, "probe::base::Header");
    ASSERT_NE(header, nullptr);
    expect_string(*header, "probe_base/probe_base_Header.json", "probe::base::Header");
    EXPECT_NE(find(*both_types, "probe::main::Payload"), nullptr);
}

/// docs/09-type-registry.md §3: the nine structs of the migration fixture, with the
/// container slot of sequence<float> and the reference of a nested struct.
TEST(TypeRegistry, DeviceInfoMatchesTheFrozenSchema)
{
    astra_idl_test::TempDir directory;
    ASSERT_FALSE(directory.path().empty());
    const astra_idl_test::CommandResult result = run_generator_on(status_example_idl(), directory.file("out"));
    ASSERT_EQ(result.exit_code, 0) << result.error;

    Json device;
    std::string error;
    ASSERT_TRUE(load_json(directory.file("out") + "/types/status/aos_status_msg_DeviceInfo.json", &device, &error))
        << error;

    const Json* version = find(device, "schema_version");
    ASSERT_NE(version, nullptr);
    EXPECT_EQ(version->number, 1);
    const Json* type_name = find(device, "type_name");
    ASSERT_NE(type_name, nullptr);
    expect_string(*type_name, "aos::status::msg::DeviceInfo", "type_name");
    const Json* idl_file = find(device, "idl_file");
    ASSERT_NE(idl_file, nullptr);
    expect_string(*idl_file, "status.idl", "idl_file");
    const Json* extensibility = find(device, "extensibility");
    ASSERT_NE(extensibility, nullptr);
    expect_string(*extensibility, "appendable", "extensibility");

    const std::vector<ExpectedField> expected = {
        {"model", 0, "string", nullptr, nullptr, -1, false},
        {"cores", 1, "int32", nullptr, nullptr, -1, false},
        {"usage_percent", 2, "float32", nullptr, nullptr, -1, false},
        {"core_usage_percent", 3, "sequence", nullptr, "float32", -1, false},
        {"temperature_c", 4, "float32", nullptr, nullptr, -1, false},
        {"power_mode", 5, "string", nullptr, nullptr, -1, false},
        {"cpu_model", 6, "string", nullptr, nullptr, -1, false},
        {"machine_id", 7, "string", nullptr, nullptr, -1, false},
    };
    const std::vector<const Json*> fields = fields_of(device);
    ASSERT_EQ(fields.size(), 8u);
    ASSERT_EQ(fields.size(), expected.size());
    for (std::size_t index = 0; index < expected.size(); ++index)
    {
        expect_field(*fields[index], expected[index]);
    }
}

/// A member that is itself a generated type carries its fully qualified name, and a
/// container of generated types carries both the element kind and that name, so a
/// decoder resolves a whole frame from the registry alone.
TEST(TypeRegistry, StatusSnapshotRefersToItsMembersByTypeName)
{
    astra_idl_test::TempDir directory;
    ASSERT_FALSE(directory.path().empty());
    const astra_idl_test::CommandResult result = run_generator_on(status_example_idl(), directory.file("out"));
    ASSERT_EQ(result.exit_code, 0) << result.error;

    Json snapshot;
    std::string error;
    ASSERT_TRUE(load_json(directory.file("out") + "/types/status/aos_status_msg_StatusSnapshot.json", &snapshot,
                          &error))
        << error;

    const std::vector<ExpectedField> expected = {
        {"device", 0, "struct", "aos::status::msg::DeviceInfo", nullptr, -1, false},
        {"memory", 1, "struct", "aos::status::msg::MemoryInfo", nullptr, -1, false},
        {"gpu", 2, "struct", "aos::status::msg::GpuInfo", nullptr, -1, false},
        {"disks", 3, "struct", "aos::status::msg::DiskInfoList", nullptr, -1, false},
        {"networks", 4, "struct", "aos::status::msg::NetworkInfoList", nullptr, -1, false},
        {"load", 5, "struct", "aos::status::msg::LoadInfo", nullptr, -1, false},
        {"stamp_ns", 6, "int64", nullptr, nullptr, -1, false},
    };
    const std::vector<const Json*> fields = fields_of(snapshot);
    ASSERT_EQ(fields.size(), expected.size());
    for (std::size_t index = 0; index < expected.size(); ++index)
    {
        expect_field(*fields[index], expected[index]);
    }

    // sequence<DiskInfo> disks: the element kind says "struct" and "type" names it.
    Json list;
    ASSERT_TRUE(load_json(directory.file("out") + "/types/status/aos_status_msg_DiskInfoList.json", &list, &error))
        << error;
    const std::vector<const Json*> disks = fields_of(list);
    ASSERT_EQ(disks.size(), 1u);
    expect_field(*disks.front(), {"disks", 0, "sequence", "aos::status::msg::DiskInfo", "struct", -1, false});
}

/// docs/09-type-registry.md §3, enum paragraph: "underlying" plus every enumerator, on
/// the source where the migration fixture has no enum (the annotated fixture does).
TEST(TypeRegistry, EnumCarriesUnderlyingAndLiterals)
{
    astra_idl_test::TempDir directory;
    ASSERT_FALSE(directory.path().empty());
    const astra_idl_test::CommandResult result =
        run_generator_on(astra_idl_test::idl_fixture_dir() + "/annotated.idl", directory.file("out"));
    ASSERT_EQ(result.exit_code, 0) << result.error;

    Json color;
    std::string error;
    ASSERT_TRUE(load_json(directory.file("out") + "/types/annotated/demo_Color.json", &color, &error)) << error;

    const Json* type_name = find(color, "type_name");
    ASSERT_NE(type_name, nullptr);
    expect_string(*type_name, "demo::Color", "type_name");
    const Json* idl_file = find(color, "idl_file");
    ASSERT_NE(idl_file, nullptr);
    expect_string(*idl_file, "annotated.idl", "idl_file");
    const Json* underlying = find(color, "underlying");
    ASSERT_NE(underlying, nullptr);
    expect_string(*underlying, "int32", "underlying");

    const Json* literals = find(color, "literals");
    ASSERT_NE(literals, nullptr);
    ASSERT_EQ(literals->kind, Json::Kind::kArray);
    const std::vector<std::pair<std::string, long long>> expected = {{"RED", 0}, {"GREEN", 1}, {"BLUE", 2}};
    ASSERT_EQ(literals->array.size(), expected.size());
    for (std::size_t index = 0; index < expected.size(); ++index)
    {
        const Json* name = find(literals->array[index], "name");
        ASSERT_NE(name, nullptr);
        expect_string(*name, expected[index].first.c_str(), "literal name");
        const Json* value = find(literals->array[index], "value");
        ASSERT_NE(value, nullptr);
        ASSERT_EQ(value->kind, Json::Kind::kNumber);
        EXPECT_EQ(value->number, expected[index].second);
    }

    // An enum carries no members, and the file keeps the uniform "fields" array.
    EXPECT_TRUE(fields_of(color).empty());

    // The struct next to it: the enum as a member, as a sequence element, an @optional
    // member, a fixed size array and a @id override.
    Json annotated;
    ASSERT_TRUE(load_json(directory.file("out") + "/types/annotated/demo_Annotated.json", &annotated, &error))
        << error;
    const std::vector<ExpectedField> fields_expected = {
        {"explicit_id", 70, "int32", nullptr, nullptr, -1, false},
        {"implicit_after", 1, "int32", nullptr, nullptr, -1, false},
        {"maybe", 2, "string", nullptr, nullptr, -1, true},
        {"grid", 3, "array", nullptr, "float32", 4, false},
        {"palette", 4, "sequence", "demo::Color", "enum", -1, false},
        {"color", 5, "enum", "demo::Color", nullptr, -1, false},
        {"tagged", 6, "int32", nullptr, nullptr, -1, false},
        {"tiny", 7, "string", nullptr, nullptr, -1, false},
        {"aliases", 8, "sequence", nullptr, "int32", -1, false},
    };
    const std::vector<const Json*> fields = fields_of(annotated);
    ASSERT_EQ(fields.size(), fields_expected.size());
    for (std::size_t index = 0; index < fields_expected.size(); ++index)
    {
        expect_field(*fields[index], fields_expected[index]);
    }
}

/// The core judgement of the schema hash (docs/design/astra_idl.md "schema hash"): one
/// digest, three projections. The C++ TypeDescriptor of the generated type, the digest a
/// consumer recomputes from the installed registry JSON, and the __astra_schema_hash__ of
/// the generated Python class must be the same 32 characters, because the wire protocol
/// drops every sample whose hash differs (docs/02-wire-protocol.md §3).
TEST(TypeRegistry, SchemaHashAgreesBetweenSchemaTableRegistryJsonAndPythonClass)
{
    astra_idl_test::TempDir directory;
    ASSERT_FALSE(directory.path().empty());
    const std::string output = directory.file("out");
    const std::string python_output = directory.file("python");

    // One run, both projections: the C++ side is compiled into this binary by
    // astra_generate_idl_types(), the JSON and the Python module are written here.
    const astra::idl::GenerateIdlResult generated =
        astra::idl::generate_idl({status_example_idl()}, {}, output, python_output, "status_msgs");
    ASSERT_TRUE(generated.ok()) << generated.error;

    std::string document;
    ASSERT_TRUE(astra_idl_test::read_file(output + "/types/status/aos_status_msg_DeviceInfo.json", &document));
    // The installed document names the .idl it came from ...
    EXPECT_NE(document.find("  \"idl_file\": \"status.idl\","), std::string::npos) << document;
    const std::string hashed = document_without_idl_file(document);
    ASSERT_FALSE(hashed.empty());
    // ... and the hashed one leaves that field empty, so the file name cannot fork the
    // identity of a type that two projects declare in different files.
    EXPECT_NE(hashed.find("  \"idl_file\": \"\","), std::string::npos) << hashed;
    const std::string from_registry = astra::idl::sha256_hex(hashed).substr(0, 32);

    std::string module;
    ASSERT_TRUE(astra_idl_test::read_file(python_output + "/status_msgs.py", &module));
    const std::string from_python = python_schema_hash(module, "class DeviceInfo(");
    ASSERT_EQ(from_python.size(), 32u) << from_python;

    const std::string from_cpp = aos::status::msg::DeviceInfo_descriptor.schema_hash == nullptr
        ? std::string()
        : aos::status::msg::DeviceInfo_descriptor.schema_hash;
    ASSERT_EQ(from_cpp.size(), 32u) << from_cpp;

    EXPECT_EQ(from_registry, from_cpp) << "registry JSON: " << from_registry;
    EXPECT_EQ(from_python, from_cpp) << "python class: " << from_python;

    // Not a tautology: the digest covers the whole document, so two types of one .idl -- and
    // therefore the same file name -- still carry different identities.
    EXPECT_NE(from_cpp, std::string(aos::status::msg::StatusSnapshot_descriptor.schema_hash));
}

/// docs/09-type-registry.md §4.1: the registry is a projection of the schema table, not
/// a second source of truth. The table is the build-time generated C++ descriptor of the
/// very same .idl, so a change that drifts one away from the other fails here.
TEST(TypeRegistry, MatchesTheCompiledSchemaTable)
{
    astra_idl_test::TempDir directory;
    ASSERT_FALSE(directory.path().empty());
    const astra_idl_test::CommandResult result = run_generator_on(status_example_idl(), directory.file("out"));
    ASSERT_EQ(result.exit_code, 0) << result.error;

    const std::vector<std::pair<std::string, const typesupport::TypeDescriptor*>> types = {
        {"status/aos_status_msg_DeviceInfo.json", &aos::status::msg::DeviceInfo_descriptor},
        {"status/aos_status_msg_StatusSnapshot.json", &aos::status::msg::StatusSnapshot_descriptor},
    };
    for (const auto& type : types)
    {
        Json document;
        std::string error;
        ASSERT_TRUE(load_json(directory.file("out") + "/types/" + type.first, &document, &error)) << error;

        const typesupport::TypeDescriptor& descriptor = *type.second;
        const Json* type_name = find(document, "type_name");
        ASSERT_NE(type_name, nullptr);
        expect_string(*type_name, descriptor.full_name, type.first + " type_name");

        const std::vector<const Json*> fields = fields_of(document);
        ASSERT_EQ(fields.size(), descriptor.field_count) << descriptor.full_name;
        for (std::size_t index = 0; index < descriptor.field_count; ++index)
        {
            const typesupport::FieldDescriptor& member = descriptor.fields[index];
            const Json& field = *fields[index];
            const std::string what = std::string(descriptor.full_name) + "::" + member.name;

            const Json* name = find(field, "name");
            ASSERT_NE(name, nullptr) << what;
            expect_string(*name, member.name, what + " name");

            const Json* id = find(field, "id");
            ASSERT_NE(id, nullptr) << what;
            ASSERT_EQ(id->kind, Json::Kind::kNumber) << what;
            EXPECT_EQ(id->number, static_cast<long long>(member.id)) << what;

            const char* kind = kind_token(member.kind);
            ASSERT_NE(kind, nullptr) << what << " uses a kind the registry test does not know";
            const Json* json_kind = find(field, "kind");
            ASSERT_NE(json_kind, nullptr) << what;
            expect_string(*json_kind, kind, what + " kind");

            const bool container = member.kind == typesupport::FieldKind::kSequence ||
                member.kind == typesupport::FieldKind::kArray;
            if (container)
            {
                const char* element = kind_token(member.element_kind);
                ASSERT_NE(element, nullptr) << what << " uses an element kind the test does not know";
                const Json* json_element = find(field, "element_kind");
                ASSERT_NE(json_element, nullptr) << what;
                expect_string(*json_element, element, what + " element_kind");
                const Json* bound = find(field, "bound");
                ASSERT_NE(bound, nullptr) << what;
                EXPECT_EQ(bound->number, static_cast<long long>(member.bound)) << what;
            }
            else
            {
                EXPECT_EQ(find(field, "element_kind"), nullptr) << what;
                EXPECT_EQ(find(field, "bound"), nullptr) << what;
            }

            // A reference names the type the table points at, which is the whole point of
            // the "type" key: a decoder resolves it without the C++ type.
            if (member.element != nullptr)
            {
                const Json* reference = find(field, "type");
                ASSERT_NE(reference, nullptr) << what;
                expect_string(*reference, member.element->full_name, what + " type");
            }
            else
            {
                EXPECT_EQ(find(field, "type"), nullptr) << what;
            }

            const Json* optional = find(field, "optional");
            if (member.is_optional)
            {
                ASSERT_NE(optional, nullptr) << what;
                EXPECT_TRUE(optional->boolean) << what;
            }
            else
            {
                EXPECT_EQ(optional, nullptr) << what << " omits a false optional";
            }
        }
    }
}
