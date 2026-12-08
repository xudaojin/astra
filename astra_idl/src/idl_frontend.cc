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
#include "astra/idl/detail/idl_frontend.hpp"

// The Cyclone IDL AST is a plain C library exported without extern "C" guards
// (idl/processor.h and friends), so a C++ consumer has to wrap it. This is the
// only translation unit in astra_idl that includes an idl/ header: upgrading
// Cyclone touches this file and nothing else (docs/design/astra_idl.md).
extern "C" {
#include <idl/processor.h>
}

#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "astra/idl/detail/file_io.hpp"

namespace astra
{
    namespace idl
    {
        namespace detail
        {
            namespace
            {

                /// Where a line of the preprocessed translation unit came from.
                struct SourceLocation
                {
                    std::string file;
                    std::uint32_t line = 0;
                };

                /// One preprocessed .idl: the text handed to the parser plus, for every
                /// line of it, the original file and line.
                struct TranslationUnit
                {
                    /// Absolute path of the input .idl.
                    std::string path;
                    /// Parser input: cpp output whose line markers were rewritten to
                    /// "#line N <file>" (the forms directive.c understands).
                    std::string text;
                    /// line_origins[i] is the origin of text line i (0 based).
                    std::vector<SourceLocation> line_origins;
                };

                std::string shell_quote(const std::string& text)
                {
                    std::string quoted = "'";
                    for (const char character : text)
                    {
                        if (character == '\'')
                        {
                            quoted += "'\\''";
                        }
                        else
                        {
                            quoted.push_back(character);
                        }
                    }
                    quoted.push_back('\'');
                    return quoted;
                }

                /// Absolute, symlink free path of @p path; @p path itself when realpath
                /// cannot resolve it (the diagnostics then keep what the user typed).
                std::string canonical_path(const std::string& path)
                {
                    char buffer[PATH_MAX];
                    if (::realpath(path.c_str(), buffer) != nullptr)
                    {
                        return std::string(buffer);
                    }
                    return path;
                }

                std::string directory_of(const std::string& path)
                {
                    const std::size_t slash = path.find_last_of('/');
                    if (slash == std::string::npos)
                    {
                        return std::string(".");
                    }
                    return slash == 0 ? std::string("/") : path.substr(0, slash);
                }

                std::string simple_name_of(const std::string& full_name)
                {
                    const std::size_t separator = full_name.rfind("::");
                    return separator == std::string::npos ? full_name : full_name.substr(separator + 2);
                }

                std::string trim(const std::string& text)
                {
                    std::size_t begin = 0;
                    while (begin < text.size() && std::isspace(static_cast<unsigned char>(text[begin])) != 0)
                    {
                        ++begin;
                    }
                    std::size_t end = text.size();
                    while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1])) != 0)
                    {
                        --end;
                    }
                    return text.substr(begin, end - begin);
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

                std::string describe(const SourceLocation& location)
                {
                    if (location.line == 0)
                    {
                        return location.file;
                    }
                    return location.file + ":" + std::to_string(location.line);
                }

                /// Captures everything written to fd 2 while it is alive.
                ///
                /// The Cyclone parser reports through idl_error(), which writes a
                /// preformatted "file:line:column: reason" line to stderr and gives the
                /// caller nothing but an idl_retcode_t. Redirecting fd 2 for the duration
                /// of one parse is what turns that into a diagnostic a library caller (and
                /// a test) can assert on.
                class StderrCapture
                {
                public:
                    StderrCapture()
                    {
                        file_ = std::tmpfile();
                        if (file_ == nullptr)
                        {
                            return;
                        }
                        saved_ = ::dup(::fileno(stderr));
                        if (saved_ < 0)
                        {
                            std::fclose(file_);
                            file_ = nullptr;
                            return;
                        }
                        std::fflush(stderr);
                        if (::dup2(::fileno(file_), ::fileno(stderr)) < 0)
                        {
                            ::close(saved_);
                            std::fclose(file_);
                            file_ = nullptr;
                            saved_ = -1;
                        }
                    }

                    StderrCapture(const StderrCapture&) = delete;
                    StderrCapture& operator=(const StderrCapture&) = delete;

                    ~StderrCapture() { (void)stop(); }

                    /// Restore fd 2 and return everything that was written in between.
                    std::string stop()
                    {
                        std::string captured;
                        if (file_ == nullptr)
                        {
                            return captured;
                        }
                        std::fflush(stderr);
                        ::dup2(saved_, ::fileno(stderr));
                        ::close(saved_);
                        std::rewind(file_);
                        char buffer[4096];
                        std::size_t read = 0;
                        while ((read = std::fread(buffer, 1, sizeof(buffer), file_)) > 0)
                        {
                            captured.append(buffer, read);
                        }
                        std::fclose(file_);
                        file_ = nullptr;
                        saved_ = -1;
                        return captured;
                    }

                private:
                    std::FILE* file_ = nullptr;
                    int saved_ = -1;
                };

                bool parse_line_marker(const std::string& line, std::uint32_t* number, std::string* file)
                {
                    if (line.size() < 3 || line.front() != '#')
                    {
                        return false;
                    }
                    std::size_t cursor = 1;
                    while (cursor < line.size() && (line[cursor] == ' ' || line[cursor] == '\t'))
                    {
                        ++cursor;
                    }
                    const std::size_t digits = cursor;
                    while (cursor < line.size() && std::isdigit(static_cast<unsigned char>(line[cursor])) != 0)
                    {
                        ++cursor;
                    }
                    if (cursor == digits)
                    {
                        return false;
                    }
                    const std::string number_text = line.substr(digits, cursor - digits);
                    while (cursor < line.size() && (line[cursor] == ' ' || line[cursor] == '\t'))
                    {
                        ++cursor;
                    }
                    if (cursor >= line.size() || line[cursor] != '"')
                    {
                        return false;
                    }
                    const std::size_t closing = line.find('"', cursor + 1);
                    if (closing == std::string::npos)
                    {
                        return false;
                    }
                    *number = static_cast<std::uint32_t>(std::strtoul(number_text.c_str(), nullptr, 10));
                    *file = line.substr(cursor + 1, closing - cursor - 1);
                    return true;
                }

                /// Run the C preprocessor over @p path and read its output and diagnostics.
                bool run_preprocessor(const std::string& path, const std::vector<std::string>& include_dirs,
                                      std::string* output, std::string* diagnostics, std::string* error)
                {
                    char output_name[] = "/tmp/astra_idl_cpp_XXXXXX";
                    char error_name[] = "/tmp/astra_idl_cpp_XXXXXX";
                    const int output_fd = ::mkstemp(output_name);
                    if (output_fd < 0)
                    {
                        *error = std::string("cannot create a temporary file: ") + std::strerror(errno);
                        return false;
                    }
                    ::close(output_fd);
                    const int error_fd = ::mkstemp(error_name);
                    if (error_fd < 0)
                    {
                        ::unlink(output_name);
                        *error = std::string("cannot create a temporary file: ") + std::strerror(errno);
                        return false;
                    }
                    ::close(error_fd);

                    std::string command = "cpp -x c -E " + shell_quote(path);
                    for (const std::string& directory : include_dirs)
                    {
                        command += " -I" + shell_quote(directory);
                    }
                    command += " 1>" + shell_quote(output_name) + " 2>" + shell_quote(error_name);
                    const int status = std::system(command.c_str());

                    std::string read_error;
                    const bool read_output = read_binary_file(output_name, output, &read_error);
                    (void)read_binary_file(error_name, diagnostics, &read_error);
                    ::unlink(output_name);
                    ::unlink(error_name);

                    if (!read_output)
                    {
                        *error = read_error;
                        return false;
                    }
                    if (status == -1 || !WIFEXITED(status) || WEXITSTATUS(status) != 0)
                    {
                        const std::string reason = trim(*diagnostics);
                        *error = reason.empty() ? ("cannot preprocess '" + path + "'") : reason;
                        return false;
                    }
                    return true;
                }

                /// Preprocess @p path into a parser input plus its line origin map.
                ///
                /// cpp line markers are rewritten from the GNU "# 5 <file>" form to
                /// "#line 5 <file>": the parser only accepts a line number >= 1 and rejects
                /// the pseudo file names cpp emits for its built-in buffers
                /// ("<built-in>", "<command-line>"), so those markers are dropped.
                bool build_translation_unit(const std::string& path, const std::vector<std::string>& include_dirs,
                                            TranslationUnit* unit, std::string* error)
                {
                    std::string output;
                    std::string diagnostics;
                    if (!run_preprocessor(path, include_dirs, &output, &diagnostics, error))
                    {
                        return false;
                    }
                    if (trim(output).empty())
                    {
                        std::string reason = trim(diagnostics);
                        if (reason.empty())
                        {
                            reason = "'" + path + "' produced an empty translation unit";
                        }
                        *error = reason;
                        return false;
                    }

                    unit->path = path;
                    std::string current_file = path;
                    std::uint32_t next_line = 1;
                    for (const std::string& line : split_lines(output))
                    {
                        std::uint32_t number = 0;
                        std::string file;
                        if (parse_line_marker(line, &number, &file))
                        {
                            if (!file.empty() && file.front() == '<')
                            {
                                continue;
                            }
                            const std::uint32_t first_line = number == 0 ? 1u : number;
                            current_file = file;
                            next_line = first_line;
                            unit->text += "#line " + std::to_string(first_line) + " \"" + file + "\"\n";
                            unit->line_origins.push_back(SourceLocation{current_file, first_line});
                            continue;
                        }
                        unit->text += line;
                        unit->text.push_back('\n');
                        unit->line_origins.push_back(SourceLocation{current_file, next_line});
                        ++next_line;
                    }
                    if (trim(unit->text).empty())
                    {
                        *error = "'" + path + "' declares nothing";
                        return false;
                    }
                    return true;
                }

                bool is_identifier_char(char character)
                {
                    return std::isalnum(static_cast<unsigned char>(character)) != 0 || character == '_';
                }

                bool matches_identifier_at(const std::string& text, std::size_t offset, const std::string& identifier)
                {
                    if (offset + identifier.size() > text.size() || text.compare(offset, identifier.size(), identifier) != 0)
                    {
                        return false;
                    }
                    if (offset > 0 && is_identifier_char(text[offset - 1]))
                    {
                        return false;
                    }
                    const std::size_t after = offset + identifier.size();
                    return after >= text.size() || !is_identifier_char(text[after]);
                }

                /// Offset of the declaration "&lt;keyword&gt; &lt;name&gt;" inside @p text, or npos.
                ///
                /// The idlc AST carries no source locations, so a rejected construct is
                /// located by scanning the preprocessed text for its declaration; the line
                /// origin map then turns the offset back into file:line.
                std::size_t find_declaration(const std::string& text, const std::string& keyword, const std::string& name)
                {
                    std::size_t offset = 0;
                    while (offset < text.size())
                    {
                        offset = text.find(keyword, offset);
                        if (offset == std::string::npos)
                        {
                            return std::string::npos;
                        }
                        if (matches_identifier_at(text, offset, keyword))
                        {
                            std::size_t cursor = offset + keyword.size();
                            while (cursor < text.size() && std::isspace(static_cast<unsigned char>(text[cursor])) != 0)
                            {
                                ++cursor;
                            }
                            if (matches_identifier_at(text, cursor, name))
                            {
                                return offset;
                            }
                        }
                        offset += keyword.size();
                    }
                    return std::string::npos;
                }

                SourceLocation origin_of_offset(const TranslationUnit& unit, std::size_t offset)
                {
                    std::size_t line = 0;
                    const std::size_t limit = std::min(offset, unit.text.size());
                    for (std::size_t index = 0; index < limit; ++index)
                    {
                        if (unit.text[index] == '\n')
                        {
                            ++line;
                        }
                    }
                    if (line < unit.line_origins.size())
                    {
                        return unit.line_origins[line];
                    }
                    return SourceLocation{unit.path, 0};
                }

                SourceLocation locate_declaration(const TranslationUnit& unit, const std::string& keyword,
                                                  const std::string& full_name)
                {
                    const std::string name = simple_name_of(full_name);
                    std::size_t offset = find_declaration(unit.text, keyword, name);
                    if (offset == std::string::npos)
                    {
                        // A name that collides with an IDL built-in type is declared with the
                        // identifier escape (docs/design/astra_common_interfaces.md section 2):
                        // the struct is `_String` while its type name is `String`.
                        offset = find_declaration(unit.text, keyword, "_" + name);
                    }
                    if (offset == std::string::npos)
                    {
                        return SourceLocation{unit.path, 0};
                    }
                    return origin_of_offset(unit, offset);
                }

                std::string scoped_name(const idl_node_t* node)
                {
                    std::vector<std::string> parts;
                    for (const idl_node_t* current = node; current != nullptr; current = current->parent)
                    {
                        const char* identifier = idl_identifier(current);
                        if (identifier != nullptr && *identifier != '\0')
                        {
                            parts.insert(parts.begin(), std::string(identifier));
                        }
                    }
                    std::string name;
                    for (std::size_t index = 0; index < parts.size(); ++index)
                    {
                        if (index != 0)
                        {
                            name += "::";
                        }
                        name += parts[index];
                    }
                    return name;
                }

                bool primitive_kind(idl_type_t type, typesupport::FieldKind* kind)
                {
                    switch (type)
                    {
                    case IDL_BOOL:
                        *kind = typesupport::FieldKind::kBool;
                        return true;
                    case IDL_CHAR:
                        *kind = typesupport::FieldKind::kChar8;
                        return true;
                    case IDL_OCTET:
                        *kind = typesupport::FieldKind::kUInt8;
                        return true;
                    case IDL_SHORT:
                        *kind = typesupport::FieldKind::kInt16;
                        return true;
                    case IDL_USHORT:
                        *kind = typesupport::FieldKind::kUInt16;
                        return true;
                    case IDL_LONG:
                        *kind = typesupport::FieldKind::kInt32;
                        return true;
                    case IDL_ULONG:
                        *kind = typesupport::FieldKind::kUInt32;
                        return true;
                    case IDL_LLONG:
                        *kind = typesupport::FieldKind::kInt64;
                        return true;
                    case IDL_ULLONG:
                        *kind = typesupport::FieldKind::kUInt64;
                        return true;
                    case IDL_INT8:
                        *kind = typesupport::FieldKind::kInt8;
                        return true;
                    case IDL_UINT8:
                        *kind = typesupport::FieldKind::kUInt8;
                        return true;
                    case IDL_INT16:
                        *kind = typesupport::FieldKind::kInt16;
                        return true;
                    case IDL_UINT16:
                        *kind = typesupport::FieldKind::kUInt16;
                        return true;
                    case IDL_INT32:
                        *kind = typesupport::FieldKind::kInt32;
                        return true;
                    case IDL_UINT32:
                        *kind = typesupport::FieldKind::kUInt32;
                        return true;
                    case IDL_INT64:
                        *kind = typesupport::FieldKind::kInt64;
                        return true;
                    case IDL_UINT64:
                        *kind = typesupport::FieldKind::kUInt64;
                        return true;
                    case IDL_FLOAT:
                        *kind = typesupport::FieldKind::kFloat32;
                        return true;
                    case IDL_DOUBLE:
                        *kind = typesupport::FieldKind::kFloat64;
                        return true;
                    default:
                        return false;
                    }
                }

                /// Resolve typedef aliases so a member is described by its base type.
                const idl_type_spec_t* resolve_aliases(const idl_type_spec_t* spec)
                {
                    if (spec == nullptr)
                    {
                        return nullptr;
                    }
                    return static_cast<const idl_type_spec_t*>(
                        idl_strip(spec, IDL_STRIP_ALIASES | IDL_STRIP_FORWARD));
                }

                /// Detect an IDL 4.2 map&lt;K,V&gt; before parsing.
                ///
                /// The vendored idlc (Cyclone 11.0.1) has no map construct and rejects it
                /// with a bare "syntax error"; scanning the preprocessed text lets the
                /// generator name the construct and the line that carry it.
                bool find_map_construct(const std::string& text, std::size_t* offset)
                {
                    std::size_t cursor = 0;
                    while (cursor < text.size())
                    {
                        cursor = text.find("map", cursor);
                        if (cursor == std::string::npos)
                        {
                            return false;
                        }
                        if (matches_identifier_at(text, cursor, "map"))
                        {
                            std::size_t next = cursor + 3;
                            while (next < text.size() && std::isspace(static_cast<unsigned char>(text[next])) != 0)
                            {
                                ++next;
                            }
                            if (next < text.size() && text[next] == '<')
                            {
                                *offset = cursor;
                                return true;
                            }
                        }
                        cursor += 3;
                    }
                    return false;
                }

                bool same_field(const FieldModel& left, const FieldModel& right)
                {
                    return left.name == right.name && left.id == right.id && left.kind == right.kind &&
                        left.is_optional == right.is_optional && left.bound == right.bound &&
                        left.element_kind == right.element_kind && left.element_name == right.element_name;
                }

                bool same_type(const TypeModel& left, const TypeModel& right)
                {
                    if (left.is_enum != right.is_enum || left.extensibility != right.extensibility ||
                        left.fields.size() != right.fields.size() || left.literals.size() != right.literals.size())
                    {
                        return false;
                    }
                    for (std::size_t index = 0; index < left.fields.size(); ++index)
                    {
                        if (!same_field(left.fields[index], right.fields[index]))
                        {
                            return false;
                        }
                    }
                    for (std::size_t index = 0; index < left.literals.size(); ++index)
                    {
                        if (left.literals[index].name != right.literals[index].name ||
                            left.literals[index].value != right.literals[index].value)
                        {
                            return false;
                        }
                    }
                    return true;
                }

                bool suppress_warning(idl_warning_t warning)
                {
                    (void)warning;
                    // Implicit extensibility and "consecutive enumerator" hints are about
                    // constructs we either reject or normalise, so they would only be noise
                    // on the generator's own stderr.
                    return false;
                }

                /// Walks the idlc AST of one translation unit and fills the type model.
                ///
                /// A rewritten module (#include, or the same module declared twice) shows up
                /// as two sibling module nodes; types are therefore keyed by their fully
                /// qualified name and a reopened scope merges into one entry.
                class ModelBuilder
                {
                public:
                    explicit ModelBuilder(FrontendResult* result) : result_(result) {}

                    void begin(std::size_t owner, const TranslationUnit* unit)
                    {
                        owner_ = owner;
                        unit_ = unit;
                    }

                    const std::string& error() const noexcept { return error_; }

                    bool run(const idl_node_t* root) { return walk_list(root); }

                private:
                    bool fail(const std::string& reason) noexcept
                    {
                        error_ = reason;
                        return false;
                    }

                    bool walk_list(const idl_node_t* node)
                    {
                        for (const idl_node_t* current = node; current != nullptr;
                             current = static_cast<const idl_node_t*>(idl_next(current)))
                        {
                            if (idl_is_module(current))
                            {
                                if (!walk_list(reinterpret_cast<const idl_node_t*>(
                                                    reinterpret_cast<const idl_module_t*>(current)->definitions)))
                                {
                                    return false;
                                }
                                continue;
                            }
                            if (idl_is_struct(current))
                            {
                                if (!add_struct(reinterpret_cast<const idl_struct_t*>(current)))
                                {
                                    return false;
                                }
                                continue;
                            }
                            if (idl_is_enum(current))
                            {
                                if (!add_enum(reinterpret_cast<const idl_enum_t*>(current)))
                                {
                                    return false;
                                }
                                continue;
                            }
                            if (idl_is_union(current))
                            {
                                const std::string name = scoped_name(current);
                                return fail(describe(locate_declaration(*unit_, "union", name)) + ": union '" + name +
                                            "' is not supported yet; S1 generates structs and enums only");
                            }
                            // typedefs are resolved where they are used, constants and
                            // forward declarations carry no type of their own, and bitmask
                            // is rejected only when a member actually uses one.
                        }
                        return true;
                    }

                    /// Extensibility of a type: an explicit annotation, otherwise @final
                    /// (the default the parser was configured with).
                    static void extensibility_from(const idl_annotation_appl_t* annotation, idl_extensibility_t value,
                                                   typesupport::Extensibility* extensibility)
                    {
                        if (annotation == nullptr)
                        {
                            *extensibility = typesupport::Extensibility::kFinal;
                            return;
                        }
                        switch (value)
                        {
                        case IDL_APPENDABLE:
                            *extensibility = typesupport::Extensibility::kAppendable;
                            return;
                        case IDL_MUTABLE:
                            *extensibility = typesupport::Extensibility::kMutable;
                            return;
                        case IDL_FINAL:
                        default:
                            *extensibility = typesupport::Extensibility::kFinal;
                            return;
                        }
                    }

                    bool add_struct(const idl_struct_t* structure)
                    {
                        TypeModel type;
                        type.full_name = scoped_name(reinterpret_cast<const idl_node_t*>(structure));
                        type.is_enum = false;
                        const SourceLocation location = locate_declaration(*unit_, "struct", type.full_name);
                        type.declared_in = location.file;
                        extensibility_from(structure->extensibility.annotation, structure->extensibility.value,
                                           &type.extensibility);
                        if (type.extensibility == typesupport::Extensibility::kMutable)
                        {
                            return fail(describe(location) + ": struct '" + type.full_name +
                                        "' is @mutable, which astra_idl does not support yet (docs/08-type-model.md §5: "
                                        "use @final or @appendable)");
                        }

                        std::uint32_t ordinal = 0;
                        for (const idl_member_t* member = structure->members; member != nullptr;
                             member = static_cast<const idl_member_t*>(idl_next(member)))
                        {
                            for (const idl_declarator_t* declarator = member->declarators; declarator != nullptr;
                                 declarator = static_cast<const idl_declarator_t*>(idl_next(declarator)))
                            {
                                FieldModel field;
                                std::string reason;
                                if (!build_field(member, declarator, ordinal, &field, &reason))
                                {
                                    return fail(describe(location) + ": member '" + type.full_name + "::" +
                                                (reason.empty() ? std::string("?") : reason));
                                }
                                type.fields.push_back(std::move(field));
                                ++ordinal;
                            }
                        }
                        return insert(std::move(type), location);
                    }

                    bool add_enum(const idl_enum_t* enumeration)
                    {
                        TypeModel type;
                        type.full_name = scoped_name(reinterpret_cast<const idl_node_t*>(enumeration));
                        type.is_enum = true;
                        const SourceLocation location = locate_declaration(*unit_, "enum", type.full_name);
                        type.declared_in = location.file;
                        extensibility_from(enumeration->extensibility.annotation, enumeration->extensibility.value,
                                           &type.extensibility);
                        if (type.extensibility == typesupport::Extensibility::kMutable)
                        {
                            return fail(describe(location) + ": enum '" + type.full_name +
                                        "' is @mutable, which astra_idl does not support yet");
                        }
                        if (enumeration->bit_bound.annotation != nullptr && enumeration->bit_bound.value != 32)
                        {
                            return fail(describe(location) + ": enum '" + type.full_name + "' declares @bit_bound(" +
                                        std::to_string(static_cast<unsigned>(enumeration->bit_bound.value)) +
                                        "), only the 32 bit default is supported");
                        }
                        for (const idl_enumerator_t* enumerator = enumeration->enumerators; enumerator != nullptr;
                             enumerator = static_cast<const idl_enumerator_t*>(idl_next(enumerator)))
                        {
                            const char* identifier = idl_identifier(enumerator);
                            if (identifier == nullptr || *identifier == '\0')
                            {
                                return fail(describe(location) + ": enum '" + type.full_name +
                                            "' has an enumerator without a name");
                            }
                            if (enumerator->value.value >
                                static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max()))
                            {
                                return fail(describe(location) + ": enumerator '" + type.full_name + "::" + identifier +
                                            "' does not fit int32");
                            }
                            type.literals.push_back(
                                LiteralModel{std::string(identifier), static_cast<std::int32_t>(enumerator->value.value)});
                        }
                        return insert(std::move(type), location);
                    }

                    /// Describe the element type of a sequence or array.
                    bool build_element(const idl_type_spec_t* spec, FieldModel* field, std::string* reason)
                    {
                        const idl_type_spec_t* resolved = resolve_aliases(spec);
                        if (resolved == nullptr)
                        {
                            *reason = "has no type";
                            return false;
                        }
                        if (idl_is_sequence(resolved) || idl_is_array(resolved))
                        {
                            *reason = "is a nested sequence, which the schema table of docs/08-type-model.md §2 "
                                      "cannot describe";
                            return false;
                        }
                        if (idl_is_string(resolved))
                        {
                            field->element_kind = typesupport::FieldKind::kString8;
                            return true;
                        }
                        if (idl_is_wstring(resolved))
                        {
                            *reason = "uses wstring, which astra_idl does not support";
                            return false;
                        }
                        if (idl_is_struct(resolved) || idl_is_enum(resolved))
                        {
                            // An anonymous nested type has no identifier of its own, and
                            // its scope chain would name the enclosing module instead.
                            const char* identifier = idl_identifier(resolved);
                            if (identifier == nullptr || *identifier == '\0')
                            {
                                *reason = "uses an anonymous type, which astra_idl does not support";
                                return false;
                            }
                            field->element_kind = idl_is_struct(resolved) ? typesupport::FieldKind::kStruct
                                                                          : typesupport::FieldKind::kEnum;
                            field->element_name = scoped_name(reinterpret_cast<const idl_node_t*>(resolved));
                            return true;
                        }
                        if (idl_is_union(resolved))
                        {
                            *reason = "uses a union, which astra_idl does not support yet";
                            return false;
                        }
                        if (idl_is_bitmask(resolved))
                        {
                            *reason = "uses a bitmask, which astra_idl does not support yet";
                            return false;
                        }
                        typesupport::FieldKind kind = typesupport::FieldKind::kBool;
                        if (!primitive_kind(idl_type(resolved), &kind))
                        {
                            *reason = std::string("uses '") + idl_construct(resolved) +
                                      "', which astra_idl does not support";
                            return false;
                        }
                        field->element_kind = kind;
                        return true;
                    }

                    bool build_field(const idl_member_t* member, const idl_declarator_t* declarator,
                                     std::uint32_t ordinal, FieldModel* field, std::string* reason)
                    {
                        const char* identifier = idl_identifier(declarator);
                        if (identifier == nullptr || *identifier == '\0')
                        {
                            *reason = "? (declarator without a name)";
                            return false;
                        }
                        const std::string name(identifier);
                        field->name = name;
                        // @id when the declaration carries one, the declaration index otherwise
                        // (docs/08-type-model.md §2).
                        field->id = declarator->id.annotation != nullptr ? declarator->id.value : ordinal;
                        field->is_optional = idl_is_optional(reinterpret_cast<const idl_node_t*>(member));

                        const idl_type_spec_t* raw = member->type_spec;
                        if (idl_is_array(declarator))
                        {
                            const idl_literal_t* dimension =
                                static_cast<const idl_literal_t*>(static_cast<const void*>(declarator->const_expr));
                            if (dimension != nullptr && idl_next(dimension) != nullptr)
                            {
                                *reason = name + " is a multidimensional array, which astra_idl does not support";
                                return false;
                            }
                            field->kind = typesupport::FieldKind::kArray;
                            const std::uint32_t size = idl_array_size(declarator);
                            field->bound = static_cast<std::int32_t>(size);
                            if (!build_element(raw, field, reason))
                            {
                                *reason = name + " " + *reason;
                                return false;
                            }
                            return true;
                        }

                        const idl_type_spec_t* spec = resolve_aliases(raw);
                        if (spec == nullptr)
                        {
                            *reason = name + " has no type";
                            return false;
                        }
                        if (idl_is_sequence(spec))
                        {
                            const idl_sequence_t* sequence = reinterpret_cast<const idl_sequence_t*>(spec);
                            field->kind = typesupport::FieldKind::kSequence;
                            field->bound = sequence->maximum == 0 ? -1 : static_cast<std::int32_t>(sequence->maximum);
                            if (!build_element(sequence->type_spec, field, reason))
                            {
                                *reason = name + " " + *reason;
                                return false;
                            }
                            return true;
                        }
                        if (idl_is_string(spec))
                        {
                            field->kind = typesupport::FieldKind::kString8;
                            field->element_kind = typesupport::FieldKind::kString8;
                            field->bound = -1;
                            return true;
                        }
                        if (idl_is_struct(spec) || idl_is_enum(spec))
                        {
                            if (!build_element(spec, field, reason))
                            {
                                *reason = name + " " + *reason;
                                return false;
                            }
                            field->kind = field->element_kind;
                            return true;
                        }
                        if (!build_element(spec, field, reason))
                        {
                            *reason = name + " " + *reason;
                            return false;
                        }
                        field->kind = field->element_kind;
                        return true;
                    }

                    bool insert(TypeModel&& type, const SourceLocation& location)
                    {
                        const auto found = index_.find(type.full_name);
                        if (found != index_.end())
                        {
                            const TypeModel& existing = result_->types[found->second];
                            if (!same_type(existing, type))
                            {
                                return fail(describe(location) + ": '" + type.full_name +
                                            "' is declared differently here and in " + existing.declared_in);
                            }
                            return true;
                        }
                        index_.emplace(type.full_name, result_->types.size());
                        type.owner = owner_;
                        result_->types.push_back(std::move(type));
                        return true;
                    }

                    FrontendResult* result_ = nullptr;
                    std::size_t owner_ = 0;
                    const TranslationUnit* unit_ = nullptr;
                    std::map<std::string, std::size_t> index_;
                    std::string error_;
                };

            } // namespace

            std::string mangled_name(const std::string& full_name)
            {
                std::string mangled;
                mangled.reserve(full_name.size());
                for (std::size_t index = 0; index < full_name.size(); ++index)
                {
                    if (full_name[index] == ':' && index + 1 < full_name.size() && full_name[index + 1] == ':')
                    {
                        mangled.push_back('_');
                        ++index;
                        continue;
                    }
                    mangled.push_back(full_name[index]);
                }
                return mangled;
            }

            FrontendResult parse_idl(const std::vector<std::string>& idl_paths,
                                     const std::vector<std::string>& include_dirs)
            {
                FrontendResult result;
                if (idl_paths.empty())
                {
                    result.error = "no .idl input";
                    return result;
                }

                std::vector<std::string> search_dirs;
                for (const std::string& directory : include_dirs)
                {
                    search_dirs.push_back(canonical_path(directory));
                }
                for (const std::string& path : idl_paths)
                {
                    if (path.empty())
                    {
                        result.error = "empty .idl input path";
                        return result;
                    }
                    const std::string absolute = canonical_path(path);
                    if (std::find(result.inputs.begin(), result.inputs.end(), absolute) != result.inputs.end())
                    {
                        result.error = "input '" + path + "' is listed twice";
                        return result;
                    }
                    result.inputs.push_back(absolute);
                    const std::string directory = directory_of(absolute);
                    if (std::find(search_dirs.begin(), search_dirs.end(), directory) == search_dirs.end())
                    {
                        search_dirs.push_back(directory);
                    }
                }

                ModelBuilder builder(&result);
                for (std::size_t index = 0; index < result.inputs.size(); ++index)
                {
                    TranslationUnit unit;
                    if (!build_translation_unit(result.inputs[index], search_dirs, &unit, &result.error))
                    {
                        return result;
                    }

                    std::size_t map_offset = 0;
                    if (find_map_construct(unit.text, &map_offset))
                    {
                        result.error = describe(origin_of_offset(unit, map_offset)) +
                            ": map<K,V> is not supported: the bundled idlc (Cyclone DDS 11.0.1) has no IDL 4.2 map; "
                            "model the association as sequence<struct { K key; V value; }> instead";
                        return result;
                    }

                    idl_pstate_t* pstate = nullptr;
                    // IDL_FLAG_KEYLIST keeps "#pragma keylist" parseable (keys are not
                    // generated in S1, but a file carrying one must not fail to parse).
                    const std::uint32_t flags = IDL_FLAG_EXTENDED_DATA_TYPES | IDL_FLAG_ANONYMOUS_TYPES |
                        IDL_FLAG_ANNOTATIONS | IDL_FLAG_KEYLIST;
                    if (idl_create_pstate(flags, nullptr, &pstate) != IDL_RETCODE_OK)
                    {
                        result.error = "cannot create an IDL parser state for '" + result.inputs[index] + "'";
                        return result;
                    }
                    // Explicit default: @final. Without it the parser assumes implicit
                    // extensibility and warns on every unannotated struct.
                    pstate->config.default_extensibility = IDL_FINAL;
                    pstate->track_warning = &suppress_warning;

                    idl_retcode_t retcode = IDL_RETCODE_OK;
                    std::string diagnostics;
                    {
                        StderrCapture capture;
                        retcode = idl_parse_string(pstate, unit.text.c_str());
                        diagnostics = capture.stop();
                    }
                    if (retcode != IDL_RETCODE_OK)
                    {
                        const std::string reason = trim(diagnostics);
                        result.error = reason.empty()
                            ? result.inputs[index] + ": cannot parse the IDL (idlc retcode " +
                                std::to_string(static_cast<int>(retcode)) + ")"
                            : reason;
                        idl_delete_pstate(pstate);
                        return result;
                    }

                    builder.begin(index, &unit);
                    const bool walked = builder.run(pstate->root);
                    const std::string walk_error = builder.error();
                    idl_delete_pstate(pstate);
                    if (!walked)
                    {
                        result.error = walk_error;
                        return result;
                    }
                }

                // A type belongs to the .idl that declares it; a type that only comes in
                // through #include and has no input of its own goes to the first input that
                // pulled it in, so every type is defined exactly once. The same lookup says
                // whether this run declares the type at all, which is the boundary of the
                // registry projection (docs/09-type-registry.md §2).
                std::map<std::string, std::size_t> owner_by_path;
                for (std::size_t index = 0; index < result.inputs.size(); ++index)
                {
                    owner_by_path.emplace(result.inputs[index], index);
                }
                for (TypeModel& type : result.types)
                {
                    const auto found = owner_by_path.find(canonical_path(type.declared_in));
                    if (found != owner_by_path.end())
                    {
                        type.owner = found->second;
                        type.declared_in_input = true;
                    }
                }
                return result;
            }

        } // namespace detail
    } // namespace idl
} // namespace astra
