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
#include "astra/logging/format.hpp"

#include <cerrno>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <unistd.h>

#include "astra/logging/detail/format.hpp"
#include "astra/logging/kind.hpp"

namespace astra::logging
{
    namespace
    {
        constexpr int64_t kNanosecondsPerSecond = 1000000000;
        constexpr int64_t kNanosecondsPerMillisecond = 1000000;

        /// One piece of a parsed pattern: either literal text or a field placeholder.
        struct Segment
        {
            enum class Field
            {
                kLiteral,
                kTime,
                kLevel,
                kProgressName,
                kFile,
                kLine,
                kFunction,
                kMessage,
            };

            Field field = Field::kLiteral;
            std::string text; ///< only for kLiteral
        };

        struct CompiledPattern
        {
            std::string pattern;
            std::vector<Segment> segments;
            /// The same pattern with the ProgressName component taken out; rendered while
            /// set_progress_name_enabled(false) is in force.
            std::vector<Segment> segments_without_progress_name;
            /// True when the pattern already renders the component, so the optional
            /// suffix of the same component is not appended a second time.
            bool places_file_context = false;
            bool places_function = false;
        };

        /// Guards every global below. Reads take the mutex only to copy a
        /// shared_ptr away and to read the two switches; rendering happens outside
        /// it, so logging threads do not serialise on each other while a formatter
        /// is being changed.
        std::mutex g_format_mutex;
        std::shared_ptr<const CompiledPattern> g_compiled;
        Formatter g_formatter;
        bool g_progress_name_enabled = true;
        bool g_file_context_enabled = false;
        bool g_function_name_enabled = false;

        /// The ProgressName component: the process name, resolved once (see
        /// detail::process_name()). Leaked on purpose: a log call from a static
        /// destructor must not read a string that was already destroyed.
        std::string* ResolveProcessName()
        {
            // glibc records basename(argv[0]) here at start-up.
            if (program_invocation_short_name != nullptr && program_invocation_short_name[0] != '\0')
            {
                return new std::string(program_invocation_short_name);
            }
            // exec* with an empty argv leaves argv[0] unusable; the executable behind the
            // /proc symlink is then the only true name.
            char path[PATH_MAX];
            const ssize_t length = ::readlink("/proc/self/exe", path, sizeof(path) - 1);
            if (length > 0)
            {
                path[static_cast<std::size_t>(length)] = '\0';
                return new std::string(detail::source_basename(path));
            }
            return new std::string("astra");
        }

        const char* ProgressName()
        {
            // One resolution per process, thread-safe, and the same value for every line.
            static const std::string* const name = ResolveProcessName();
            return name->c_str();
        }

        Segment::Field FieldFromName(const std::string& name, bool* known)
        {
            *known = true;
            if (name == "time")
            {
                return Segment::Field::kTime;
            }
            if (name == "level")
            {
                return Segment::Field::kLevel;
            }
            if (name == "progress_name")
            {
                return Segment::Field::kProgressName;
            }
            if (name == "file")
            {
                return Segment::Field::kFile;
            }
            if (name == "line")
            {
                return Segment::Field::kLine;
            }
            if (name == "function")
            {
                return Segment::Field::kFunction;
            }
            if (name == "message")
            {
                return Segment::Field::kMessage;
            }
            *known = false;
            return Segment::Field::kLiteral;
        }

        /// The same segments with the ProgressName component taken out.
        ///
        /// A disabled component may not leave its bracket pair behind: "[{progress_name}] "
        /// becomes "" (not "[] "), and a space-separated "{progress_name} " loses its
        /// space instead of gaining a second one. Compiled once together with the pattern,
        /// so turning the component off never re-parses anything.
        std::vector<Segment> WithoutProgressName(const std::vector<Segment>& segments)
        {
            std::vector<Segment> reduced;
            reduced.reserve(segments.size());
            /// Set by a dropped placeholder that took its opening bracket with it: the very
            /// same bracket pair's closing "]" (and the space after it) goes next.
            bool strip_closing_bracket = false;
            for (const Segment& segment : segments)
            {
                if (segment.field == Segment::Field::kProgressName)
                {
                    const bool opened = !reduced.empty() && reduced.back().field == Segment::Field::kLiteral &&
                                        !reduced.back().text.empty() && reduced.back().text.back() == '[';
                    if (opened)
                    {
                        reduced.back().text.pop_back();
                        strip_closing_bracket = true;
                    }
                    else if (!reduced.empty() && reduced.back().field == Segment::Field::kLiteral &&
                             !reduced.back().text.empty() && reduced.back().text.back() == ' ')
                    {
                        reduced.back().text.pop_back();
                    }
                    continue;
                }
                Segment copy = segment;
                if (strip_closing_bracket)
                {
                    strip_closing_bracket = false;
                    if (copy.field == Segment::Field::kLiteral && !copy.text.empty() && copy.text.front() == ']')
                    {
                        copy.text.erase(0, 1);
                        if (!copy.text.empty() && copy.text.front() == ' ')
                        {
                            copy.text.erase(0, 1);
                        }
                    }
                }
                reduced.push_back(std::move(copy));
            }
            return reduced;
        }

        std::shared_ptr<const CompiledPattern> Compile(const std::string& pattern)
        {
            auto compiled = std::make_shared<CompiledPattern>();
            compiled->pattern = pattern;

            std::string literal;
            const auto flush_literal = [&compiled, &literal]()
            {
                if (!literal.empty())
                {
                    Segment segment;
                    segment.field = Segment::Field::kLiteral;
                    segment.text = literal;
                    compiled->segments.push_back(std::move(segment));
                    literal.clear();
                }
            };

            bool places_time = false;
            for (std::size_t index = 0; index < pattern.size(); ++index)
            {
                const char current = pattern[index];
                if (current == '{')
                {
                    if (index + 1 < pattern.size() && pattern[index + 1] == '{')
                    {
                        literal.push_back('{');
                        ++index;
                        continue;
                    }
                    const std::size_t close = pattern.find('}', index + 1);
                    if (close == std::string::npos)
                    {
                        throw std::invalid_argument("astra_logging: format pattern has an unterminated placeholder at offset " +
                                                    std::to_string(index) + " (use {{ for a literal brace)");
                    }
                    const std::string name = pattern.substr(index + 1, close - index - 1);
                    bool known = false;
                    const Segment::Field field = FieldFromName(name, &known);
                    if (!known)
                    {
                        throw std::invalid_argument(
                            "astra_logging: unknown placeholder '{" + name +
                            "}'; supported: {time} {level} {progress_name} {message} {file} {line} {function}");
                    }
                    flush_literal();
                    Segment segment;
                    segment.field = field;
                    compiled->segments.push_back(std::move(segment));
                    index = close;
                    switch (field)
                    {
                    case Segment::Field::kTime:
                        places_time = true;
                        break;
                    case Segment::Field::kFile:
                    case Segment::Field::kLine:
                        compiled->places_file_context = true;
                        break;
                    case Segment::Field::kFunction:
                        compiled->places_function = true;
                        break;
                    default:
                        break;
                    }
                    continue;
                }
                if (current == '}' && index + 1 < pattern.size() && pattern[index + 1] == '}')
                {
                    literal.push_back('}');
                    ++index;
                    continue;
                }
                literal.push_back(current);
            }
            flush_literal();

            // The timestamp is a mandatory component: a pattern that would hide it is
            // rejected instead of being silently rewritten, so the caller sees why.
            if (!places_time)
            {
                throw std::invalid_argument(
                    "astra_logging: the timestamp cannot be disabled; pattern '" + pattern +
                    "' must contain {time} (the Timestamp, Level and Message components are always rendered)");
            }
            compiled->segments_without_progress_name = WithoutProgressName(compiled->segments);
            return compiled;
        }

        std::shared_ptr<const CompiledPattern> DefaultCompiled()
        {
            static const std::shared_ptr<const CompiledPattern> compiled = Compile(kDefaultFormatPattern);
            return compiled;
        }

        void AppendField(std::string* line, Segment::Field field, const LogRecord& record, bool use_color)
        {
            switch (field)
            {
            case Segment::Field::kTime:
                *line += detail::format_timestamp(record.stamp_ns);
                return;
            case Segment::Field::kLevel:
            {
                const char* ansi = use_color ? detail::kind_ansi_color(record.kind) : "";
                line->append(ansi);
                *line += to_string(record.kind);
                if (use_color && ansi[0] != '\0')
                {
                    *line += "\033[0m";
                }
                return;
            }
            case Segment::Field::kProgressName:
                *line += detail::process_name();
                return;
            case Segment::Field::kFile:
                *line += detail::source_basename(record.file);
                return;
            case Segment::Field::kLine:
                *line += std::to_string(record.line);
                return;
            case Segment::Field::kFunction:
                *line += (record.function != nullptr && record.function[0] != '\0') ? record.function : "unknown";
                return;
            case Segment::Field::kMessage:
                *line += record.message;
                return;
            case Segment::Field::kLiteral:
                return;
            }
        }

    } // namespace

    namespace detail
    {
        const char* kind_ansi_color(Kind kind)
        {
            switch (kind)
            {
            case Kind::Trace:
                return "\033[90m";
            case Kind::Debug:
                return "\033[36m";
            case Kind::Info:
                return "\033[32m";
            case Kind::Warn:
                return "\033[33m";
            case Kind::Error:
                return "\033[31m";
            case Kind::Fatal:
                return "\033[1;31m";
            }
            return "";
        }

        std::string format_timestamp(int64_t stamp_ns)
        {
            int64_t seconds = stamp_ns / kNanosecondsPerSecond;
            int64_t nanoseconds = stamp_ns % kNanosecondsPerSecond;
            if (nanoseconds < 0)
            {
                nanoseconds += kNanosecondsPerSecond;
                seconds -= 1;
            }
            const std::time_t time_seconds = static_cast<std::time_t>(seconds);
            std::tm broken_down{};
            if (::localtime_r(&time_seconds, &broken_down) == nullptr)
            {
                broken_down = std::tm{};
            }
            char stamp[64];
            std::snprintf(stamp, sizeof(stamp), "%04d-%02d-%02d %02d:%02d:%02d.%03lld", broken_down.tm_year + 1900,
                          broken_down.tm_mon + 1, broken_down.tm_mday, broken_down.tm_hour, broken_down.tm_min,
                          broken_down.tm_sec, static_cast<long long>(nanoseconds / kNanosecondsPerMillisecond));
            return std::string(stamp);
        }

        const char* process_name() { return ProgressName(); }

        const char* source_basename(const char* path)
        {
            if (path == nullptr || path[0] == '\0')
            {
                return "unknown";
            }
            const char* last_component = path;
            for (const char* cursor = path; cursor[0] != '\0'; ++cursor)
            {
                if (cursor[0] == '/')
                {
                    last_component = cursor + 1;
                }
            }
            return last_component[0] == '\0' ? "unknown" : last_component;
        }

    } // namespace detail

    void set_format_pattern(const std::string& pattern)
    {
        const std::shared_ptr<const CompiledPattern> compiled =
            Compile(pattern.empty() ? kDefaultFormatPattern : pattern);
        const std::lock_guard<std::mutex> lock(g_format_mutex);
        g_compiled = compiled;
    }

    void set_formatter(Formatter formatter)
    {
        const std::lock_guard<std::mutex> lock(g_format_mutex);
        g_formatter = std::move(formatter);
    }

    std::string format_pattern()
    {
        const std::lock_guard<std::mutex> lock(g_format_mutex);
        return (g_compiled != nullptr) ? g_compiled->pattern : kDefaultFormatPattern;
    }

    void set_progress_name_enabled(bool enabled)
    {
        const std::lock_guard<std::mutex> lock(g_format_mutex);
        g_progress_name_enabled = enabled;
    }

    bool progress_name_enabled()
    {
        const std::lock_guard<std::mutex> lock(g_format_mutex);
        return g_progress_name_enabled;
    }

    void set_file_context_enabled(bool enabled)
    {
        const std::lock_guard<std::mutex> lock(g_format_mutex);
        g_file_context_enabled = enabled;
    }

    bool file_context_enabled()
    {
        const std::lock_guard<std::mutex> lock(g_format_mutex);
        return g_file_context_enabled;
    }

    void set_function_name_enabled(bool enabled)
    {
        const std::lock_guard<std::mutex> lock(g_format_mutex);
        g_function_name_enabled = enabled;
    }

    bool function_name_enabled()
    {
        const std::lock_guard<std::mutex> lock(g_format_mutex);
        return g_function_name_enabled;
    }

    std::string format_record(const LogRecord& record, bool use_color)
    {
        std::shared_ptr<const CompiledPattern> compiled;
        Formatter formatter;
        bool progress_name = true;
        bool file_context = false;
        bool function_name = false;
        {
            const std::lock_guard<std::mutex> lock(g_format_mutex);
            compiled = (g_compiled != nullptr) ? g_compiled : DefaultCompiled();
            formatter = g_formatter;
            progress_name = g_progress_name_enabled;
            file_context = g_file_context_enabled;
            function_name = g_function_name_enabled;
        }
        if (formatter)
        {
            std::string line = formatter(record, use_color);
            // Hard rule, applied to a custom renderer too: no line without its stamp.
            const std::string stamp = detail::format_timestamp(record.stamp_ns);
            if (line.compare(0, stamp.size(), stamp) != 0)
            {
                line.insert(0, stamp + " ");
            }
            return line;
        }

        const std::vector<Segment>& segments =
            progress_name ? compiled->segments : compiled->segments_without_progress_name;
        std::string line;
        line.reserve(64 + record.message.size());
        for (const Segment& segment : segments)
        {
            if (segment.field == Segment::Field::kLiteral)
            {
                line += segment.text;
            }
            else
            {
                AppendField(&line, segment.field, record, use_color);
            }
        }
        if (file_context && !compiled->places_file_context)
        {
            line += " [";
            line += detail::source_basename(record.file);
            line += ':';
            line += std::to_string(record.line);
            line += ']';
        }
        if (function_name && !compiled->places_function)
        {
            line += " [";
            line += (record.function != nullptr && record.function[0] != '\0') ? record.function : "unknown";
            line += ']';
        }
        return line;
    }

} // namespace astra::logging
