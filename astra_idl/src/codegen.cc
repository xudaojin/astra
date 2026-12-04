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
#include "astra/idl/detail/codegen.hpp"

#include <cctype>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "astra/idl/detail/schema_hash.hpp"

namespace astra
{
    namespace idl
    {
        namespace
        {

            bool is_identifier(std::string_view text)
            {
                if (text.empty())
                {
                    return false;
                }
                const auto first = static_cast<unsigned char>(text.front());
                if (std::isalpha(first) == 0 && first != static_cast<unsigned char>('_'))
                {
                    return false;
                }
                for (const char character : text)
                {
                    const auto value = static_cast<unsigned char>(character);
                    if (std::isalnum(value) == 0 && value != static_cast<unsigned char>('_'))
                    {
                        return false;
                    }
                }
                return true;
            }

            /// 1-based line of @p path inside @p file, or 0 when unknown.
            int source_line(const google::protobuf::FileDescriptorProto& file, const std::vector<int>& path)
            {
                if (!file.has_source_code_info())
                {
                    return 0;
                }
                for (const google::protobuf::SourceCodeInfo::Location& location : file.source_code_info().location())
                {
                    if (location.path_size() != static_cast<int>(path.size()))
                    {
                        continue;
                    }
                    bool matches = true;
                    for (int i = 0; i < location.path_size(); ++i)
                    {
                        if (location.path(i) != path[static_cast<std::size_t>(i)])
                        {
                            matches = false;
                            break;
                        }
                    }
                    if (matches && location.span_size() > 0)
                    {
                        return location.span(0) + 1;
                    }
                }
                return 0;
            }

            std::string format_location(const google::protobuf::FileDescriptorProto& file, const std::vector<int>& path)
            {
                std::string text = "file '" + file.name() + "'";
                const int line = source_line(file, path);
                if (line > 0)
                {
                    text += ":" + std::to_string(line);
                }
                return text;
            }

            struct TypeCounts
            {
                int enums = 0;
                int services = 0;
            };

            void count_enums(const google::protobuf::DescriptorProto& message, TypeCounts* counts)
            {
                counts->enums += message.enum_type_size();
                for (const google::protobuf::DescriptorProto& nested : message.nested_type())
                {
                    count_enums(nested, counts);
                }
            }

            TypeCounts count_types(const google::protobuf::FileDescriptorProto& file)
            {
                TypeCounts counts;
                counts.enums += file.enum_type_size();
                counts.services += file.service_size();
                for (const google::protobuf::DescriptorProto& message : file.message_type())
                {
                    count_enums(message, &counts);
                }
                return counts;
            }

            /// Collect messages of one repeated field, appending @p field_number and the
            /// index to @p path so diagnostics can point at the declaration.
            bool collect_messages(const google::protobuf::FileDescriptorProto& file,
                                  const google::protobuf::RepeatedPtrField<google::protobuf::DescriptorProto>& messages,
                                  const std::string& scope, const std::vector<int>& scope_path, int field_number,
                                  std::vector<std::string>* full_names, std::string* error)
            {
                for (int i = 0; i < messages.size(); ++i)
                {
                    const google::protobuf::DescriptorProto& message = messages.Get(i);
                    std::vector<int> path = scope_path;
                    path.push_back(field_number);
                    path.push_back(i);
                    if (!is_identifier(message.name()))
                    {
                        *error = format_location(file, path) + ": message name '" + message.name() +
                            "' is not usable as a C++ identifier";
                        return false;
                    }
                    const std::string full_name = scope.empty() ? message.name() : scope + "." + message.name();
                    full_names->push_back(full_name);
                    // nested_type is field 3 of DescriptorProto.
                    if (!collect_messages(file, message.nested_type(), full_name, path, 3, full_names, error))
                    {
                        return false;
                    }
                }
                return true;
            }

        } // namespace

        std::string proto_stem(std::string_view file_name)
        {
            const std::size_t slash = file_name.find_last_of('/');
            std::string stem(file_name.substr(slash == std::string_view::npos ? 0 : slash + 1));
            constexpr std::string_view kExtension = ".proto";
            if (stem.size() > kExtension.size() &&
                stem.compare(stem.size() - kExtension.size(), kExtension.size(), kExtension) == 0)
            {
                stem.erase(stem.size() - kExtension.size());
            }
            else
            {
                const std::size_t dot = stem.find_last_of('.');
                if (dot != std::string::npos)
                {
                    stem.erase(dot);
                }
            }
            return stem;
        }

        std::string header_guard(std::string_view stem)
        {
            std::string guard;
            guard.reserve(stem.size() + 12);
            for (const char character : stem)
            {
                const auto value = static_cast<unsigned char>(character);
                guard.push_back(std::isalnum(value) != 0 ? static_cast<char>(std::toupper(value)) : '_');
            }
            guard += "_ASTRA_HPP_";
            return guard;
        }

        std::string message_symbol(std::string_view full_name)
        {
            std::string symbol(full_name);
            for (char& character : symbol)
            {
                if (character == '.')
                {
                    character = '_';
                }
            }
            return symbol;
        }

        std::string cpp_relative_type_name(std::string_view relative_name)
        {
            std::string name(relative_name);
            std::string qualified;
            qualified.reserve(name.size() + 4);
            for (const char character : name)
            {
                if (character == '.')
                {
                    qualified += "::";
                }
                else
                {
                    qualified.push_back(character);
                }
            }
            return qualified;
        }

        std::string cpp_type_name(std::string_view full_name)
        {
            std::string name;
            name.reserve(full_name.size() + 8);
            name += "::";
            for (const char character : full_name)
            {
                if (character == '.')
                {
                    name += "::";
                }
                else
                {
                    name.push_back(character);
                }
            }
            return name;
        }

        bool message_full_names(const google::protobuf::FileDescriptorProto& file, std::vector<std::string>* full_names,
                                std::string* error)
        {
            full_names->clear();
            std::string scope;
            if (!file.package().empty())
            {
                std::size_t begin = 0;
                while (begin <= file.package().size())
                {
                    const std::size_t dot = file.package().find('.', begin);
                    const std::string part =
                        file.package().substr(begin, dot == std::string::npos ? std::string::npos : dot - begin);
                    if (!is_identifier(part))
                    {
                        *error = format_location(file, {2}) + ": package component '" + part +
                            "' is not usable as a C++ identifier";
                        return false;
                    }
                    begin = (dot == std::string::npos) ? file.package().size() + 1 : dot + 1;
                }
                scope = file.package();
            }
            // message_type is field 4 of FileDescriptorProto.
            return collect_messages(file, file.message_type(), scope, {}, 4, full_names, error);
        }

        bool render_file(const google::protobuf::FileDescriptorProto& file, std::string_view schema_hash,
                         RenderedFile* rendered, std::string* skip_reason, std::string* error)
        {
            skip_reason->clear();
            rendered->header_name.clear();
            rendered->header_text.clear();
            rendered->source_name.clear();
            rendered->source_text.clear();

            const std::string stem = proto_stem(file.name());
            if (stem.empty())
            {
                *error = "file '" + file.name() + "': cannot derive '<stem>.astra.*' from the file name";
                return false;
            }
            if (schema_hash.size() != kSchemaHashLength)
            {
                *error = "file '" + file.name() + "': schema hash must be " + std::to_string(kSchemaHashLength) +
                    " hexadecimal characters, got " + std::to_string(schema_hash.size());
                return false;
            }

            std::vector<std::string> full_names;
            if (!message_full_names(file, &full_names, error))
            {
                return false;
            }
            if (full_names.empty())
            {
                const TypeCounts counts = count_types(file);
                *skip_reason = "no message definitions (enums: " + std::to_string(counts.enums) +
                    ", services: " + std::to_string(counts.services) + ")";
                return false;
            }

            const std::string guard = header_guard(stem);
            rendered->header_name = stem + ".astra.hpp";
            rendered->source_name = stem + ".astra.cc";

            std::string& header = rendered->header_text;
            header += "#ifndef " + guard + "\n";
            header += "#define " + guard + "\n";
            header += "#include <memory>\n";
            header += "#include \"astra/typesupport/protobuf_type_support.hpp\"\n";
            header += "#include \"" + stem + ".pb.h\"\n";
            header += "namespace astra_generated {\n";
            for (const std::string& full_name : full_names)
            {
                const std::string symbol = message_symbol(full_name);
                header += "extern const char " + symbol + "_type_name[];\n";
                header += "extern const char " + symbol + "_schema_hash[];\n";
                header += "::astra::typesupport::TypeSupportPtr " + symbol + "_type_support();\n";
            }
            header += "}  // namespace astra_generated\n";

            // ADL hook: an unqualified astra_msg_type_support(pointer) resolves through
            // the message's own namespace, so a generic client layer can find the
            // TypeSupport without including rclcpp and without a trait specialization.
            const std::string& package = file.package();
            for (const std::string& full_name : full_names)
            {
                const std::string relative = package.empty() ? full_name : full_name.substr(package.size() + 1);
                if (!package.empty())
                {
                    std::string open;
                    std::string close;
                    std::string qualified;
                    std::size_t begin = 0;
                    while (begin <= package.size())
                    {
                        const std::size_t dot = package.find('.', begin);
                        const std::string part =
                            package.substr(begin, dot == std::string::npos ? std::string::npos : dot - begin);
                        open += std::string(open.empty() ? "" : " ") + "namespace " + part + " {";
                        close += std::string(close.empty() ? "" : " ") + "}";
                        qualified += (qualified.empty() ? "" : "::") + part;
                        begin = (dot == std::string::npos) ? package.size() + 1 : dot + 1;
                    }
                    header += open + "\n";
                    header += "inline ::astra::typesupport::TypeSupportPtr astra_msg_type_support(" +
                        cpp_relative_type_name(relative) + "*) {\n";
                    header += "  return ::astra_generated::" + message_symbol(full_name) + "_type_support();\n";
                    header += "}\n";
                    header += close + "  // namespace " + qualified + "\n";
                }
                else
                {
                    header += "inline ::astra::typesupport::TypeSupportPtr astra_msg_type_support(" +
                        cpp_relative_type_name(relative) + "*) {\n";
                    header += "  return ::astra_generated::" + message_symbol(full_name) + "_type_support();\n";
                    header += "}\n";
                }
            }

            header += "#endif  // " + guard + "\n";

            std::string& source = rendered->source_text;
            source += "#include \"" + rendered->header_name + "\"\n";
            // register_type_support() lives in type_registry.hpp and the generated header
            // only needs protobuf_type_support.hpp; the runtime registration is the one
            // thing this translation unit adds on top of the message header.
            source += "#include \"astra/typesupport/type_registry.hpp\"\n";
            source += "namespace astra_generated {\n";
            for (const std::string& full_name : full_names)
            {
                const std::string symbol = message_symbol(full_name);
                source += "const char " + symbol + "_type_name[] = \"" + full_name + "\";\n";
                source += "const char " + symbol + "_schema_hash[] = \"" + std::string(schema_hash) + "\";\n";
                source += "::astra::typesupport::TypeSupportPtr " + symbol + "_type_support() {\n";
                source += "  static const ::astra::typesupport::TypeSupportPtr instance =\n";
                source += "      std::make_shared<::astra::typesupport::ProtobufTypeSupport<" +
                    cpp_type_name(full_name) + ">>(\n";
                source += "          " + symbol + "_type_name, " + symbol + "_schema_hash);\n";
                source += "  return instance;\n";
                source += "}\n";
            }
            source += "}  // namespace astra_generated\n";
            source += "namespace {\n";
            for (const std::string& full_name : full_names)
            {
                const std::string symbol = message_symbol(full_name);
                source += "[[maybe_unused]] const bool " + symbol + "_registered =\n";
                source += "    ::astra::typesupport::register_type_support(\n";
                source += "        ::astra_generated::" + symbol + "_type_support());\n";
            }
            source += "}  // namespace\n";
            return true;
        }

    } // namespace idl
} // namespace astra
