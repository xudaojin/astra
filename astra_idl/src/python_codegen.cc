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
 * @date    2026-12-08
 *****************************************************************************/
#include "astra/idl/detail/python_codegen.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "astra/idl/detail/type_registry.hpp"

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

                /// True when @p name is usable as a Python module name.
                bool is_identifier(const std::string& name)
                {
                    for (std::size_t index = 0; index < name.size(); ++index)
                    {
                        const char character = name[index];
                        const bool lowercase = character >= 'a' && character <= 'z';
                        const bool uppercase = character >= 'A' && character <= 'Z';
                        const bool digit = character >= '0' && character <= '9';
                        const bool underscore = character == '_';
                        const bool acceptable = index == 0 ? (lowercase || uppercase || underscore)
                                                          : (lowercase || uppercase || digit || underscore);
                        if (!acceptable)
                        {
                            return false;
                        }
                    }
                    return !name.empty();
                }

                /// Python source of one string literal. Escaping the backslash first keeps
                /// the JSON document this is used on byte identical to what the registry
                /// wrote to disk (docs/09-type-registry.md section 3).
                std::string python_string(const std::string& text)
                {
                    std::string escaped = "'";
                    for (const char character : text)
                    {
                        switch (character)
                        {
                        case '\\':
                            escaped += "\\\\";
                            break;
                        case '\'':
                            escaped += "\\'";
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
                            if (static_cast<unsigned char>(character) < 0x20 ||
                                static_cast<unsigned char>(character) == 0x7f)
                            {
                                constexpr const char kHex[] = "0123456789abcdef";
                                const auto value = static_cast<unsigned char>(character);
                                escaped += "\\x";
                                escaped.push_back(kHex[(value >> 4) & 0x0f]);
                                escaped.push_back(kHex[value & 0x0f]);
                            }
                            else
                            {
                                escaped.push_back(character);
                            }
                            break;
                        }
                    }
                    escaped += '\'';
                    return escaped;
                }

                /// "aos::status::msg::DeviceInfo" -> "DeviceInfo", the Python class name.
                std::string leaf_name_of(const std::string& full_name)
                {
                    const std::size_t separator = full_name.find_last_of(':');
                    return separator == std::string::npos ? full_name : full_name.substr(separator + 1);
                }

                /// A reference as rosidl prints it in get_fields_and_field_types():
                /// "aos::status::msg::DeviceInfo" -> "aos/status/msg/DeviceInfo".
                std::string reference_name(const std::string& full_name)
                {
                    std::string converted;
                    for (std::size_t index = 0; index < full_name.size(); ++index)
                    {
                        if (index + 1 < full_name.size() && full_name[index] == ':' && full_name[index + 1] == ':')
                        {
                            converted += '/';
                            ++index;
                            continue;
                        }
                        converted += full_name[index];
                    }
                    return converted;
                }

                /// IDL type name of one scalar kind, in the spelling rosidl uses
                /// (float32 is "float", float64 is "double", bool is "boolean").
                const char* idl_scalar_name(typesupport::FieldKind kind)
                {
                    switch (kind)
                    {
                    case typesupport::FieldKind::kBool:
                        return "boolean";
                    case typesupport::FieldKind::kChar8:
                        return "char";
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
                        return "float";
                    case typesupport::FieldKind::kFloat64:
                        return "double";
                    case typesupport::FieldKind::kString8:
                        return "string";
                    default:
                        return nullptr;
                    }
                }

                /// The type string of one element: a scalar name or the referenced type.
                std::string element_type_string(const FieldModel& field)
                {
                    const char* scalar = idl_scalar_name(field.element_kind);
                    return scalar == nullptr ? reference_name(field.element_name) : std::string(scalar);
                }

                /// The mapping rosidl generated messages return from
                /// get_fields_and_field_types(): "sequence<T>", "T[N]" or a plain type.
                std::string field_type_string(const FieldModel& field)
                {
                    if (field.kind == typesupport::FieldKind::kSequence)
                    {
                        return "sequence<" + element_type_string(field) + ">";
                    }
                    if (field.kind == typesupport::FieldKind::kArray)
                    {
                        return element_type_string(field) + "[" + std::to_string(field.bound) + "]";
                    }
                    const char* scalar = idl_scalar_name(field.kind);
                    return scalar == nullptr ? reference_name(field.element_name) : std::string(scalar);
                }

                /// The Python default of one scalar: an immutable literal, so it is safe as a
                /// default argument.
                std::string scalar_default(typesupport::FieldKind kind)
                {
                    switch (kind)
                    {
                    case typesupport::FieldKind::kBool:
                        return "False";
                    case typesupport::FieldKind::kInt8:
                    case typesupport::FieldKind::kUInt8:
                    case typesupport::FieldKind::kInt16:
                    case typesupport::FieldKind::kUInt16:
                    case typesupport::FieldKind::kInt32:
                    case typesupport::FieldKind::kUInt32:
                    case typesupport::FieldKind::kInt64:
                    case typesupport::FieldKind::kUInt64:
                    case typesupport::FieldKind::kChar8:
                    case typesupport::FieldKind::kEnum:
                        return "0";
                    case typesupport::FieldKind::kFloat32:
                    case typesupport::FieldKind::kFloat64:
                        return "0.0";
                    case typesupport::FieldKind::kString8:
                        return "''";
                    default:
                        return "None";
                    }
                }

                /// The value a constructor argument defaults to. A composite, a container and
                /// an @optional member default to None: a mutable default argument would be one
                /// object shared by every message of the process.
                std::string default_argument(const FieldModel& field)
                {
                    return field.is_optional ? "None" : scalar_default(field.kind);
                }

                /// The default of one element inside a fixed size array.
                std::string element_default(const FieldModel& field)
                {
                    if (field.element_kind == typesupport::FieldKind::kStruct)
                    {
                        return leaf_name_of(field.element_name) + "()";
                    }
                    return scalar_default(field.element_kind);
                }

                /// The body of one constructor parameter: assign the member, building a fresh
                /// container or composite when the caller left it out.
                std::string constructor_body(const FieldModel& field)
                {
                    const std::string assignment = "        self." + field.name + " = " + field.name + "\n";
                    if (field.is_optional)
                    {
                        return assignment;
                    }
                    if (field.kind == typesupport::FieldKind::kStruct)
                    {
                        return "        if " + field.name + " is None:\n" + "            " + field.name + " = " +
                            leaf_name_of(field.element_name) + "()\n" + assignment;
                    }
                    if (field.kind == typesupport::FieldKind::kSequence)
                    {
                        return "        if " + field.name + " is None:\n" + "            " + field.name + " = []\n" +
                            assignment;
                    }
                    if (field.kind == typesupport::FieldKind::kArray)
                    {
                        std::string elements;
                        for (std::int32_t index = 0; index < field.bound; ++index)
                        {
                            elements += index == 0 ? "" : ", ";
                            elements += element_default(field);
                        }
                        return "        if " + field.name + " is None:\n" + "            " + field.name + " = [" +
                            elements + "]\n" + assignment;
                    }
                    return assignment;
                }

                /// True when @p field embeds @p type_name by value, i.e. when the Python
                /// default of that member constructs the class of @p type_name, so that class
                /// has to be defined first.
                bool embeds_by_value(const FieldModel& field, const std::string& type_name)
                {
                    if (field.is_optional)
                    {
                        return false;
                    }
                    const bool direct = field.kind == typesupport::FieldKind::kStruct;
                    const bool in_array = field.kind == typesupport::FieldKind::kArray &&
                        field.element_kind == typesupport::FieldKind::kStruct;
                    return (direct || in_array) && field.element_name == type_name;
                }

                /// Enumerations first, then the structures in an order where every class a
                /// default value constructs is defined before the class that constructs it.
                bool order_types(const FrontendResult& model, std::vector<const TypeModel*>* ordered,
                                 std::string* error)
                {
                    std::vector<const TypeModel*> remaining;
                    for (const TypeModel& type : model.types)
                    {
                        if (type.is_enum)
                        {
                            ordered->push_back(&type);
                        }
                        else
                        {
                            remaining.push_back(&type);
                        }
                    }
                    while (!remaining.empty())
                    {
                        std::vector<const TypeModel*> deferred;
                        for (const TypeModel* candidate : remaining)
                        {
                            bool ready = true;
                            for (const FieldModel& field : candidate->fields)
                            {
                                for (const TypeModel* other : remaining)
                                {
                                    if (other != candidate && embeds_by_value(field, other->full_name))
                                    {
                                        ready = false;
                                    }
                                }
                            }
                            if (ready)
                            {
                                ordered->push_back(candidate);
                            }
                            else
                            {
                                deferred.push_back(candidate);
                            }
                        }
                        if (deferred.size() == remaining.size())
                        {
                            *error = "the message type '" + remaining.front()->full_name +
                                "' embeds itself by value, which no message can default construct";
                            return false;
                        }
                        remaining = deferred;
                    }
                    return true;
                }

                /// One generated class: the registry document of its type, the typed
                /// constructor and the reflection method a rosidl generated message carries.
                std::string render_class(const TypeModel& type, const std::string& schema_hash)
                {
                    const std::string leaf = leaf_name_of(type.full_name);
                    std::string text = "\nclass " + leaf + (type.is_enum ? ":\n" : "(_Message):\n");
                    if (type.is_enum)
                    {
                        text += "    \"\"\"" + type.full_name +
                            ": the enumeration literals as int constants, in declaration order.\"\"\"\n";
                        for (const LiteralModel& literal : type.literals)
                        {
                            text += "    " + literal.name + " = " + std::to_string(literal.value) + "\n";
                        }
                        if (type.literals.empty())
                        {
                            text += "    pass\n";
                        }
                    }
                    else
                    {
                        text += "    \"\"\"" + type.full_name +
                            ": one message of this type, with one attribute per IDL member.\"\"\"\n";
                        text += "\n    __slots__ = (";
                        for (std::size_t index = 0; index < type.fields.size(); ++index)
                        {
                            text += index == 0 ? "" : ", ";
                            text += python_string(type.fields[index].name);
                        }
                        text += ")\n";
                    }
                    text += "\n    __astra_type_name__ = " + python_string(type.full_name) + "\n";
                    text += "    __astra_schema_hash__ = " + python_string(schema_hash) + "\n";
                    text += "    __astra_schema__ = __astra_types__[" + python_string(type.full_name) + "]\n";

                    if (!type.is_enum)
                    {
                        text += "\n    def __init__(self";
                        if (!type.fields.empty())
                        {
                            text += ", *, ";
                        }
                        std::string body;
                        for (std::size_t index = 0; index < type.fields.size(); ++index)
                        {
                            const FieldModel& field = type.fields[index];
                            text += index == 0 ? "" : ", ";
                            text += field.name + "=" + default_argument(field);
                            body += constructor_body(field);
                        }
                        text += "):\n";
                        text += body.empty() ? "        pass\n" : body;
                    }

                    text += "\n    def get_fields_and_field_types(self):\n";
                    text += "        \"\"\"The field to IDL type mapping of a rosidl generated message.\"\"\"\n";
                    if (type.fields.empty())
                    {
                        text += "        return {}\n";
                    }
                    else
                    {
                        text += "        return {\n";
                        for (const FieldModel& field : type.fields)
                        {
                            text += "            " + python_string(field.name) + ": " + python_string(field_type_string(field)) +
                                ",\n";
                        }
                        text += "        }\n";
                    }
                    return text;
                }

                /// The module: the licence header, the schema documents of every type of the
                /// run, then one class per type in dependency order and the name to class map
                /// a nested member is decoded through.
                std::string render_module(const FrontendResult& model, const std::vector<const TypeModel*>& ordered,
                                          std::string* error)
                {
                    std::string text;
                    text += "# ==============================================================================\n";
                    text += "# Copyright 2026 The Waytous Authors. All Rights Reserved.\n";
                    text += "#\n";
                    text += "# Licensed under the Apache License, Version 2.0 (the \"License\");\n";
                    text += "# you may not use this file except in compliance with the License.\n";
                    text += "# You may obtain a copy of the License at\n";
                    text += "#\n";
                    text += "# http://www.apache.org/licenses/LICENSE-2.0\n";
                    text += "#\n";
                    text += "# Unless required by applicable law or agreed to in writing, software\n";
                    text += "# distributed under the License is distributed on an \"AS IS\" BASIS,\n";
                    text += "# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.\n";
                    text += "# See the License for the specific language governing permissions and\n";
                    text += "# limitations under the License.\n";
                    text += "#\n";
                    text += "# GENERATED FILE - DO NOT EDIT.\n";
                    text += "# Generated by astra_idl_gen from an .idl file; run the generator again instead of\n";
                    text += "# editing this file (docs/design/astra_rclpy.md section 5).\n";
                    text += "# ==============================================================================\n";
                    text += "\n\"\"\"The message classes of ";
                    for (std::size_t index = 0; index < model.inputs.size(); ++index)
                    {
                        text += index == 0 ? "" : ", ";
                        text += base_name_of(model.inputs[index]);
                    }
                    text += ".\n\n";
                    text += "One class per type, with one attribute per IDL member and the registry document of\n";
                    text += "its type in __astra_schema__. astra_rclpy drives the codec from that document, so\n";
                    text += "these classes and the installed type registry of docs/09-type-registry.md cannot\n";
                    text += "describe different models.\n";
                    text += "\"\"\"\n\n";
                    text += "import json as _json\n\n";
                    text += "from astra_rclpy.message import Message as _Message\n\n";
                    text += "ASTRA_SCHEMA_VERSION = " + std::to_string(kTypeRegistrySchemaVersion) + "\n\n";
                    // One document per type, rendered once: the registry file on disk and the
                    // string this module carries are the same text (see type_schema_hash()).
                    std::map<std::string, std::string> documents;
                    for (const TypeModel& type : model.types)
                    {
                        if (type.owner >= model.inputs.size())
                        {
                            *error = "the type '" + type.full_name + "' has no owning .idl in this run";
                            return std::string();
                        }
                        documents.emplace(type.full_name,
                                          render_type_document(type, base_name_of(model.inputs[type.owner])));
                    }
                    text += "#: The per type registry document of every type of this module, verbatim.\n";
                    text += "ASTRA_SCHEMA_DOCS = {\n";
                    for (const TypeModel& type : model.types)
                    {
                        text += "    " + python_string(type.full_name) + ": " + python_string(documents[type.full_name]) +
                            ",\n";
                    }
                    text += "}\n\n";
                    text += "#: type name -> its schema document, parsed once at import.\n";
                    text += "__astra_types__ = {_name: _json.loads(_text) for _name, _text in ASTRA_SCHEMA_DOCS.items()}\n";

                    for (const TypeModel* type : ordered)
                    {
                        // The wire identity the Python class carries (docs/design/astra_rclpy.md
                        // §5): the same digest type_schema_hash() gives the generated C++
                        // TypeDescriptor (docs/design/astra_idl.md "schema hash").
                        text += render_class(*type, type_schema_hash(*type));
                    }

                    text += "\n#: type name -> the generated class, what a nested member decodes into.\n";
                    text += "__astra_classes__ = {\n";
                    for (const TypeModel* type : ordered)
                    {
                        text += "    " + python_string(type->full_name) + ": " + leaf_name_of(type->full_name) + ",\n";
                    }
                    text += "}\n";
                    return text;
                }

            } // namespace

            bool render_python_module(const FrontendResult& model, const std::string& module_name,
                                      std::vector<RenderedIdlFile>* files, std::string* error)
            {
                if (!is_identifier(module_name))
                {
                    *error = "the Python module name '" + module_name + "' is not a Python identifier";
                    return false;
                }
                // Two types cannot share one class name inside one module.
                std::map<std::string, std::string> leaves;
                for (const TypeModel& type : model.types)
                {
                    const std::string leaf = leaf_name_of(type.full_name);
                    const auto inserted = leaves.emplace(leaf, type.full_name);
                    if (!inserted.second)
                    {
                        *error = "the types '" + inserted.first->second + "' and '" + type.full_name +
                            "' both map to the Python class name '" + leaf + "'; generate them into separate modules";
                        return false;
                    }
                }
                std::vector<const TypeModel*> ordered;
                if (!order_types(model, &ordered, error))
                {
                    return false;
                }
                RenderedIdlFile file;
                file.file_name = module_name + ".py";
                file.text = render_module(model, ordered, error);
                if (!error->empty())
                {
                    return false;
                }
                files->push_back(std::move(file));
                return true;
            }

        } // namespace detail
    } // namespace idl
} // namespace astra
