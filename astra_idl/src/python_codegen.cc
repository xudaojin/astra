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

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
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

                /// The module a referenced type is imported from: "builtin_interfaces::msg::Time"
                /// -> "builtin_interfaces.msg", i.e. <pkg>/msg/__init__.py on PYTHONPATH
                /// (docs/design/astra_rclpy.md section 5). Empty when @p full_name carries no
                /// package component, e.g. a top level "Time".
                std::string module_name_of(const std::string& full_name)
                {
                    std::string module = reference_name(full_name);
                    const std::size_t separator = module.find_last_of('/');
                    if (separator == std::string::npos)
                    {
                        return std::string();
                    }
                    module.erase(separator);
                    std::replace(module.begin(), module.end(), '/', '.');
                    return module;
                }

                /// The struct or enum one member names, i.e. the type whose Python class the
                /// generated code spells: the member itself, or the element of a container.
                /// Empty for a primitive member.
                std::string referenced_type_of(const FieldModel& field)
                {
                    const bool composite = field.element_kind == typesupport::FieldKind::kStruct ||
                        field.element_kind == typesupport::FieldKind::kEnum;
                    return composite ? field.element_name : std::string();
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
                /// @p types are the types this module defines a class for; a type it only
                /// imports is defined by its own module, so it imposes no order here.
                bool order_types(const std::vector<const TypeModel*>& types,
                                 std::vector<const TypeModel*>* ordered, std::string* error)
                {
                    std::vector<const TypeModel*> remaining;
                    for (const TypeModel* type : types)
                    {
                        if (type->is_enum)
                        {
                            ordered->push_back(type);
                        }
                        else
                        {
                            remaining.push_back(type);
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

                /// Claim the Python class name of @p full_name, the name this module binds it to.
                /// One name has one meaning inside a module, so a second type mapping to the
                /// same name -- declared here or imported from another package -- is refused
                /// instead of silently shadowing the first one.
                bool claim_class_name(const std::string& full_name, std::map<std::string, std::string>* leaves,
                                      std::string* error)
                {
                    const std::string leaf = leaf_name_of(full_name);
                    const auto inserted = leaves->emplace(leaf, full_name);
                    if (inserted.second)
                    {
                        return true;
                    }
                    *error = "the types '" + inserted.first->second + "' (" +
                        module_name_of(inserted.first->second) + ") and '" + full_name + "' (" +
                        module_name_of(full_name) + ") both map to the Python class name '" + leaf +
                        "'; one module binds one name per class, so one of the two types has to be renamed";
                    return false;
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

                /// What one generated module takes from the message packages it references
                /// instead of declaring itself (docs/design/astra_rclpy.md section 5).
                struct PythonImports
                {
                    /// Module ("builtin_interfaces.msg") -> the class names taken from it, sorted
                    /// by name, so one "from <module> import a, b" line carries all of them and
                    /// the output does not depend on the order the members were declared in.
                    std::map<std::string, std::vector<std::string>> by_module;
                    /// Fully qualified name of every imported type, sorted.
                    std::vector<std::string> names;
                };

                /// The module: the licence header, the imports of the packages it references, the
                /// schema documents of every described type, then one class per type this run
                /// declares in dependency order and the name to class map a nested member is
                /// decoded through.
                ///
                /// @p ordered are the types this module defines a class for, @p described the
                /// types whose schema document it carries (those plus every type it references)
                /// and @p imports the classes it takes from another package.
                std::string render_module(const FrontendResult& model, const std::vector<const TypeModel*>& ordered,
                                          const std::vector<const TypeModel*>& described, const PythonImports& imports,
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
                    text += "# Generated by idl_msgs_gen from an .idl file; run the generator again instead of\n";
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
                    text += "from astra_rclpy.message import Message as _Message\n";
                    if (!imports.by_module.empty())
                    {
                        text += "# The classes of the types this package references and another package declares: a\n";
                        text += "# nested member is the class of the module that owns the type, never a copy of it.\n";
                        for (const auto& entry : imports.by_module)
                        {
                            text += "from " + entry.first + " import ";
                            for (std::size_t index = 0; index < entry.second.size(); ++index)
                            {
                                text += index == 0 ? "" : ", ";
                                text += entry.second[index];
                            }
                            text += "\n";
                        }
                    }
                    text += "\n";
                    text += "ASTRA_SCHEMA_VERSION = " + std::to_string(kTypeRegistrySchemaVersion) + "\n\n";
                    // One document per type, rendered once: the registry file on disk and the
                    // string this module carries are the same text (see type_schema_hash()).
                    std::map<std::string, std::string> documents;
                    for (const TypeModel* type : described)
                    {
                        // A type this run declares is filed under the input that owns it; one it
                        // only pulls in through #include names the file that declares it, so the
                        // document is the byte identical one the owning package generates.
                        if (type->declared_in_input && type->owner >= model.inputs.size())
                        {
                            *error = "the type '" + type->full_name + "' has no owning .idl in this run";
                            return std::string();
                        }
                        const std::string& origin =
                            type->declared_in_input ? model.inputs[type->owner] : type->declared_in;
                        documents.emplace(type->full_name, render_type_document(*type, base_name_of(origin)));
                    }
                    text += "#: The per type registry document of every type of this module, verbatim.\n";
                    text += "ASTRA_SCHEMA_DOCS = {\n";
                    for (const TypeModel* type : described)
                    {
                        text += "    " + python_string(type->full_name) + ": " +
                            python_string(documents[type->full_name]) + ",\n";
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
                    for (const std::string& name : imports.names)
                    {
                        text += "    " + python_string(name) + ": " + leaf_name_of(name) + ",\n";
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
                // The types this run declares, i.e. the ones this module defines a class for. A
                // type the run only pulled in through #include belongs to the package that
                // declares it, and this module imports that class instead of defining a second
                // one -- the same boundary docs/09-type-registry.md section 2 draws for the
                // registry projection.
                std::vector<const TypeModel*> declared;
                std::map<std::string, const TypeModel*> declared_by_name;
                for (const TypeModel& type : model.types)
                {
                    if (!type.declared_in_input)
                    {
                        continue;
                    }
                    declared.push_back(&type);
                    declared_by_name.emplace(type.full_name, &type);
                }

                // The classes the members of those types name and this run does not declare:
                // the packages this module imports from (docs/design/astra_rclpy.md section 5).
                std::map<std::string, std::string> imported;
                std::map<std::string, std::set<std::string>> import_names;
                for (const TypeModel* type : declared)
                {
                    for (const FieldModel& field : type->fields)
                    {
                        const std::string reference = referenced_type_of(field);
                        if (reference.empty() || declared_by_name.count(reference) != 0)
                        {
                            continue;
                        }
                        const std::string module = module_name_of(reference);
                        if (module.empty())
                        {
                            *error = "the type '" + reference + "', named by '" + type->full_name +
                                "', carries no package component, so this module cannot import it";
                            return false;
                        }
                        imported.emplace(reference, module);
                        import_names[module].insert(leaf_name_of(reference));
                    }
                }

                // One class name, one meaning: a member is written by the class name of its type,
                // so a class imported from another package cannot share that name with a class
                // this module declares or with a class of a third package.
                std::map<std::string, std::string> leaves;
                for (const auto& entry : declared_by_name)
                {
                    if (!claim_class_name(entry.first, &leaves, error))
                    {
                        return false;
                    }
                }
                for (const auto& entry : imported)
                {
                    if (!claim_class_name(entry.first, &leaves, error))
                    {
                        return false;
                    }
                }

                PythonImports imports;
                imports.names.reserve(imported.size());
                for (const auto& entry : imported)
                {
                    imports.names.push_back(entry.first);
                }
                for (const auto& entry : import_names)
                {
                    imports.by_module.emplace(entry.first,
                                              std::vector<std::string>(entry.second.begin(), entry.second.end()));
                }

                // The schema documents this module carries: the closure of the references of
                // the types it declares. It has to be the closure and not just the direct ones,
                // because the codec resolves a nested schema through the module of the message
                // the caller encodes (astra_rclpy.message.schema_of reads the module of the
                // class first), so a member three levels down asks this module for its document
                // as well.
                std::map<std::string, const TypeModel*> by_name;
                for (const TypeModel& type : model.types)
                {
                    by_name.emplace(type.full_name, &type);
                }
                std::set<std::string> reachable;
                std::vector<std::string> pending;
                for (const TypeModel* type : declared)
                {
                    pending.push_back(type->full_name);
                }
                while (!pending.empty())
                {
                    const std::string name = pending.back();
                    pending.pop_back();
                    if (!reachable.insert(name).second)
                    {
                        continue;
                    }
                    const auto found = by_name.find(name);
                    if (found == by_name.end())
                    {
                        *error = "the type '" + name + "' is referenced by this module but is not part of the run";
                        return false;
                    }
                    for (const FieldModel& field : found->second->fields)
                    {
                        const std::string reference = referenced_type_of(field);
                        if (!reference.empty() && reachable.count(reference) == 0)
                        {
                            pending.push_back(reference);
                        }
                    }
                }
                // In the order the inputs were read, so the document list of a module does not
                // depend on the order its members happen to be visited in.
                std::vector<const TypeModel*> described;
                for (const TypeModel& type : model.types)
                {
                    if (reachable.count(type.full_name) != 0)
                    {
                        described.push_back(&type);
                    }
                }

                std::vector<const TypeModel*> ordered;
                if (!order_types(declared, &ordered, error))
                {
                    return false;
                }
                RenderedIdlFile file;
                file.file_name = module_name + ".py";
                file.text = render_module(model, ordered, described, imports, error);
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
