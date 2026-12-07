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
#include "astra/idl/detail/type_registry.hpp"

#include <cstddef>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "astra/idl/detail/sha256.hpp"

namespace astra
{
    namespace idl
    {
        namespace detail
        {
            namespace
            {

                /// Base name of a path: "aos/status.idl" -> "status.idl".
                std::string base_name_of(const std::string& path)
                {
                    const std::size_t slash = path.find_last_of('/');
                    return slash == std::string::npos ? path : path.substr(slash + 1);
                }

                /// Base name without its extension: "aos/status.idl" -> "status", the
                /// &lt;idl stem&gt; directory of the registry and of the schema table.
                std::string stem_of(const std::string& path)
                {
                    const std::string name = base_name_of(path);
                    const std::size_t dot = name.find_last_of('.');
                    return (dot == std::string::npos || dot == 0) ? name : name.substr(0, dot);
                }

                /// @p text as a JSON string literal, quotes included. IDL identifiers need
                /// no escape, but a tool must never read a broken document if one ever does.
                std::string json_string(const std::string& text)
                {
                    std::string escaped = "\"";
                    for (const char character : text)
                    {
                        switch (character)
                        {
                        case '"':
                            escaped += "\\\"";
                            break;
                        case '\\':
                            escaped += "\\\\";
                            break;
                        case '\n':
                            escaped += "\\n";
                            break;
                        case '\r':
                            escaped += "\\r";
                            break;
                        case '\t':
                            escaped += "\\t";
                            break;
                        default:
                            if (static_cast<unsigned char>(character) < 0x20)
                            {
                                // The six character universal JSON escape; it is the one a
                                // decoder needs for the control range.
                                constexpr const char kHex[] = "0123456789abcdef";
                                const auto value = static_cast<unsigned char>(character);
                                escaped += "\\u00";
                                escaped.push_back(kHex[(value >> 4) & 0x0F]);
                                escaped.push_back(kHex[value & 0x0F]);
                            }
                            else
                            {
                                escaped.push_back(character);
                            }
                            break;
                        }
                    }
                    escaped += '"';
                    return escaped;
                }

                /// Kind token of one FieldModel (docs/09-type-registry.md §3): the lowercase
                /// name of the FieldKind the schema table carries, one to one.
                const char* json_kind(typesupport::FieldKind kind)
                {
                    switch (kind)
                    {
                    case typesupport::FieldKind::kBool:
                        return "bool";
                    case typesupport::FieldKind::kInt8:
                        return "int8";
                    case typesupport::FieldKind::kUInt8:
                        return "uint8";
                    case typesupport::FieldKind::kInt16:
                        return "int16";
                    case typesupport::FieldKind::kUInt16:
                        return "uint16";
                    case typesupport::FieldKind::kInt32:
                        return "int32";
                    case typesupport::FieldKind::kUInt32:
                        return "uint32";
                    case typesupport::FieldKind::kInt64:
                        return "int64";
                    case typesupport::FieldKind::kUInt64:
                        return "uint64";
                    case typesupport::FieldKind::kFloat32:
                        return "float32";
                    case typesupport::FieldKind::kFloat64:
                        return "float64";
                    case typesupport::FieldKind::kChar8:
                        return "char8";
                    case typesupport::FieldKind::kString8:
                        return "string";
                    case typesupport::FieldKind::kEnum:
                        return "enum";
                    case typesupport::FieldKind::kStruct:
                        return "struct";
                    case typesupport::FieldKind::kUnion:
                        return "union";
                    case typesupport::FieldKind::kSequence:
                        return "sequence";
                    case typesupport::FieldKind::kArray:
                        return "array";
                    case typesupport::FieldKind::kMap:
                    default:
                        return "map";
                    }
                }

                const char* json_extensibility(typesupport::Extensibility extensibility)
                {
                    switch (extensibility)
                    {
                    case typesupport::Extensibility::kAppendable:
                        return "appendable";
                    case typesupport::Extensibility::kMutable:
                        return "mutable";
                    case typesupport::Extensibility::kFinal:
                    default:
                        return "final";
                    }
                }

                /// True when the member is a container, i.e. when element_kind and bound
                /// carry meaning (docs/09-type-registry.md §3).
                bool is_container(typesupport::FieldKind kind)
                {
                    return kind == typesupport::FieldKind::kSequence || kind == typesupport::FieldKind::kArray ||
                        kind == typesupport::FieldKind::kMap;
                }

                /// True when the kind names a generated type rather than a primitive.
                bool is_reference(typesupport::FieldKind kind)
                {
                    return kind == typesupport::FieldKind::kStruct || kind == typesupport::FieldKind::kEnum ||
                        kind == typesupport::FieldKind::kUnion;
                }

                /// One member of the "fields" array, compact: name, id, kind, then the
                /// reference type or the container slot, then the presence flag.
                ///
                /// "type" is the fully qualified name of a reference, so a decoder resolves
                /// a nested struct or an enum across files from this file alone. It is
                /// omitted for primitives; "optional" only appears when it is true, because
                /// absent means false (docs/09-type-registry.md §3).
                std::string render_field(const FieldModel& field)
                {
                    std::string text = "{\"name\": " + json_string(field.name) + ", \"id\": " +
                        std::to_string(field.id) + ", \"kind\": \"" + json_kind(field.kind) + "\"";
                    if (is_reference(field.kind) && !field.element_name.empty())
                    {
                        text += ", \"type\": " + json_string(field.element_name);
                    }
                    if (is_container(field.kind))
                    {
                        text += ", \"element_kind\": \"" + std::string(json_kind(field.element_kind)) + "\"";
                        if (is_reference(field.element_kind) && !field.element_name.empty())
                        {
                            text += ", \"type\": " + json_string(field.element_name);
                        }
                        // Always present on a container: -1 is "unbounded", which a decoder
                        // has to tell apart from a bound it can preallocate for.
                        text += ", \"bound\": " + std::to_string(field.bound);
                    }
                    if (field.is_optional)
                    {
                        text += ", \"optional\": true";
                    }
                    text += "}";
                    return text;
                }

                /// One "types/<stem>/<mangled>.json" file (docs/09-type-registry.md §3).
                ///
                /// Both a struct and an enum carry "fields" (empty for an enum), so a
                /// consumer indexes one array either way; an enum adds "underlying" and
                /// "literals".
                std::string render_type_file(const TypeModel& type, const std::string& idl_file)
                {
                    std::string text = "{\n";
                    text += "  \"schema_version\": " + std::to_string(kTypeRegistrySchemaVersion) + ",\n";
                    text += "  \"type_name\": " + json_string(type.full_name) + ",\n";
                    text += "  \"idl_file\": " + json_string(idl_file) + ",\n";
                    text += "  \"extensibility\": \"" + std::string(json_extensibility(type.extensibility)) +
                        "\",\n";
                    text += "  \"fields\": [";
                    for (std::size_t index = 0; index < type.fields.size(); ++index)
                    {
                        text += index == 0 ? "\n" : ",\n";
                        text += "    " + render_field(type.fields[index]);
                    }
                    text += type.fields.empty() ? "]" : "\n  ]";
                    if (type.is_enum)
                    {
                        // The generated C++ enum is "enum class X : int32_t" and the literal
                        // table carries int32 values, so the underlying type is fixed.
                        text += ",\n  \"underlying\": \"int32\",\n";
                        text += "  \"literals\": [";
                        for (std::size_t index = 0; index < type.literals.size(); ++index)
                        {
                            text += index == 0 ? "\n" : ",\n";
                            text += "    {\"name\": " + json_string(type.literals[index].name) +
                                ", \"value\": " + std::to_string(type.literals[index].value) + "}";
                        }
                        text += type.literals.empty() ? "]" : "\n  ]";
                    }
                    text += "\n}\n";
                    return text;
                }

                /// "types/index.json": every type of the run mapped to its file, relative
                /// to the registry directory (docs/09-type-registry.md §2).
                std::string render_index(const std::map<std::string, std::string>& types)
                {
                    std::string text = "{\n";
                    text += "  \"schema_version\": " + std::to_string(kTypeRegistrySchemaVersion) + ",\n";
                    text += "  \"types\": {";
                    std::size_t written = 0;
                    for (const auto& entry : types)
                    {
                        text += written == 0 ? "\n" : ",\n";
                        text += "    " + json_string(entry.first) + ": " + json_string(entry.second);
                        ++written;
                    }
                    text += types.empty() ? "}\n" : "\n  }\n";
                    text += "}\n";
                    return text;
                }

            } // namespace

            std::string render_type_document(const TypeModel& type, const std::string& idl_file)
            {
                return render_type_file(type, idl_file);
            }

            std::string type_schema_hash(const TypeModel& type)
            {
                // docs/02-wire-protocol.md §5 asks for 32 lowercase hex characters, and the
                // registry document without its file name is the projection that is hashed:
                // two processes that agree on the schema document agree on the bytes, and
                // the file a type was declared in cannot fork the identity.
                const std::string digest = sha256_hex(render_type_document(type, std::string()));
                return digest.substr(0, kSchemaHashLength);
            }

            bool render_type_registry(const FrontendResult& model, std::vector<RenderedIdlFile>* files,
                                      std::string* error)
            {
                // Sorted by type name, so index.json does not depend on the order the
                // inputs were listed in.
                std::map<std::string, std::string> index;
                for (const TypeModel& type : model.types)
                {
                    // One registry per message package describes what that package
                    // declares. A type this run only pulled in through #include is
                    // described by the registry of the package that declares it, and a
                    // reader resolves it by merging the registries of the packages it has
                    // installed (astra_rclpy.registry does exactly that), so writing it
                    // here too would describe one type twice and make every merge warn
                    // (docs/09-type-registry.md §2). The descriptor and the header of such
                    // a type are unaffected: they are still generated from the input that
                    // pulled it in, which is what keeps a cross package member compiling.
                    if (!type.declared_in_input)
                    {
                        continue;
                    }
                    if (type.owner >= model.inputs.size())
                    {
                        *error = "type '" + type.full_name + "' has no owning .idl in this run";
                        return false;
                    }
                    const std::string idl_file = base_name_of(model.inputs[type.owner]);
                    const std::string relative = stem_of(idl_file) + "/" + mangled_name(type.full_name) + ".json";

                    RenderedIdlFile file;
                    file.file_name = std::string(kTypeRegistryRoot) + "/" + relative;
                    file.text = render_type_file(type, idl_file);
                    files->push_back(std::move(file));

                    index.emplace(type.full_name, relative);
                }

                // Last: a build that stops half way leaves no index pointing at a file
                // that was never written.
                RenderedIdlFile file;
                file.file_name = std::string(kTypeRegistryRoot) + "/index.json";
                file.text = render_index(index);
                files->push_back(std::move(file));
                return true;
            }

        } // namespace detail
    } // namespace idl
} // namespace astra
