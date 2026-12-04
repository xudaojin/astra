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

#include <cstdint>
#include <cstdio>
#include <ctime>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "astra/logging/detail/format.hpp"
#include "astra/logging/severity.hpp"

namespace astra::logging
{
    namespace
    {
        constexpr int64_t kNanosecondsPerSecond = 1000000000;

        /// One piece of a parsed pattern: either literal text or a field placeholder.
        struct Segment
        {
            enum class Field
            {
                kLiteral,
                kTime,
                kSeverity,
                kLogger,
                kFile,
                kLine,
                kThreadId,
                kProcessId,
                kMessage,
            };

            Field field = Field::kLiteral;
            std::string text; ///< only for kLiteral
        };

        struct CompiledPattern
        {
            std::string pattern;
            std::vector<Segment> segments;
        };

        /// Guards the two globals below. Reads take the mutex only to copy a
        /// shared_ptr away; rendering happens outside it, so logging threads do not
        /// serialise on each other while a formatter is being changed.
        std::mutex g_format_mutex;
        std::shared_ptr<const CompiledPattern> g_compiled;
        Formatter g_formatter;

        Segment::Field FieldFromName(const std::string& name, bool* known)
        {
            *known = true;
            if (name == "time")
            {
                return Segment::Field::kTime;
            }
            if (name == "severity")
            {
                return Segment::Field::kSeverity;
            }
            if (name == "logger")
            {
                return Segment::Field::kLogger;
            }
            if (name == "file")
            {
                return Segment::Field::kFile;
            }
            if (name == "line")
            {
                return Segment::Field::kLine;
            }
            if (name == "tid")
            {
                return Segment::Field::kThreadId;
            }
            if (name == "pid")
            {
                return Segment::Field::kProcessId;
            }
            if (name == "message")
            {
                return Segment::Field::kMessage;
            }
            *known = false;
            return Segment::Field::kLiteral;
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
                            "}'; supported: {time} {severity} {logger} {file} {line} {tid} {pid} {message}");
                    }
                    flush_literal();
                    Segment segment;
                    segment.field = field;
                    compiled->segments.push_back(std::move(segment));
                    index = close;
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
            case Segment::Field::kSeverity:
            {
                const char* ansi = use_color ? detail::severity_ansi_color(record.severity) : "";
                line->append(ansi);
                *line += to_string(record.severity);
                if (use_color && ansi[0] != '\0')
                {
                    *line += "\033[0m";
                }
                return;
            }
            case Segment::Field::kLogger:
                if (record.logger_name != nullptr)
                {
                    *line += record.logger_name;
                }
                return;
            case Segment::Field::kFile:
                *line += detail::source_basename(record.file);
                return;
            case Segment::Field::kLine:
                *line += std::to_string(record.line);
                return;
            case Segment::Field::kThreadId:
                *line += std::to_string(record.thread_id);
                return;
            case Segment::Field::kProcessId:
                *line += std::to_string(record.process_id);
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
        const char* severity_ansi_color(Severity severity)
        {
            switch (severity)
            {
            case Severity::Trace:
                return "\033[90m";
            case Severity::Debug:
                return "\033[36m";
            case Severity::Info:
                return "\033[32m";
            case Severity::Warn:
                return "\033[33m";
            case Severity::Error:
                return "\033[31m";
            case Severity::Fatal:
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
            std::snprintf(stamp, sizeof(stamp), "%04d-%02d-%02d %02d:%02d:%02d.%09lld", broken_down.tm_year + 1900,
                          broken_down.tm_mon + 1, broken_down.tm_mday, broken_down.tm_hour, broken_down.tm_min,
                          broken_down.tm_sec, static_cast<long long>(nanoseconds));
            return std::string(stamp);
        }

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

    std::string format_record(const LogRecord& record, bool use_color)
    {
        std::shared_ptr<const CompiledPattern> compiled;
        Formatter formatter;
        {
            const std::lock_guard<std::mutex> lock(g_format_mutex);
            compiled = (g_compiled != nullptr) ? g_compiled : DefaultCompiled();
            formatter = g_formatter;
        }
        if (formatter)
        {
            return formatter(record, use_color);
        }

        std::string line;
        line.reserve(64 + record.message.size());
        for (const Segment& segment : compiled->segments)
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
        return line;
    }

} // namespace astra::logging
