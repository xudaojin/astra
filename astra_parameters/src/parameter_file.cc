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
#include "astra/parameters/detail/parameter_file.hpp"

#include <sys/stat.h>

#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace astra
{
    namespace parameters
    {
        namespace detail
        {
            namespace
            {

                bool IsSpace(char character) { return character == ' ' || character == '\t'; }

                std::string ErrorAt(const std::string& path, std::size_t line, const std::string& message)
                {
                    return path + ":" + std::to_string(line) + ": " + message;
                }

                bool IsReservedWord(const std::string& text)
                {
                    // YAML 1.1 spellings this subset deliberately rejects instead of guessing:
                    // they are either null or a boolean in YAML, and silently turning them into a
                    // string is exactly the kind of quiet reinterpretation the loader must not do.
                    static const char* const kReserved[] = {
                        "null",  "Null",  "NULL",  "~",     "yes",   "Yes",  "YES",  "no",   "No",   "NO",
                        "on",    "On",    "ON",    "off",   "Off",   "OFF",  ".inf", ".Inf", ".INF", "-.inf",
                        "-.Inf", "-.INF", "+.inf", "+.Inf", "+.INF", ".nan", ".NaN", ".NAN"};
                    for (const char* word : kReserved)
                    {
                        if (text == word)
                        {
                            return true;
                        }
                    }
                    return false;
                }

                bool LooksLikeInteger(const std::string& text)
                {
                    std::size_t index = 0;
                    if (index < text.size() && (text[index] == '+' || text[index] == '-'))
                    {
                        ++index;
                    }
                    const std::size_t digits_start = index;
                    while (index < text.size() && text[index] >= '0' && text[index] <= '9')
                    {
                        ++index;
                    }
                    return index == text.size() && index > digits_start;
                }

                bool LooksLikeDouble(const std::string& text)
                {
                    std::size_t index = 0;
                    if (index < text.size() && (text[index] == '+' || text[index] == '-'))
                    {
                        ++index;
                    }
                    const std::size_t whole_start = index;
                    while (index < text.size() && text[index] >= '0' && text[index] <= '9')
                    {
                        ++index;
                    }
                    const bool has_whole = index > whole_start;
                    bool has_dot = false;
                    bool has_fraction = false;
                    if (index < text.size() && text[index] == '.')
                    {
                        has_dot = true;
                        ++index;
                        const std::size_t fraction_start = index;
                        while (index < text.size() && text[index] >= '0' && text[index] <= '9')
                        {
                            ++index;
                        }
                        has_fraction = index > fraction_start;
                    }
                    if (!has_whole && !has_fraction)
                    {
                        return false;
                    }
                    bool has_exponent = false;
                    if (index < text.size() && (text[index] == 'e' || text[index] == 'E'))
                    {
                        has_exponent = true;
                        ++index;
                        if (index < text.size() && (text[index] == '+' || text[index] == '-'))
                        {
                            ++index;
                        }
                        const std::size_t exponent_start = index;
                        while (index < text.size() && text[index] >= '0' && text[index] <= '9')
                        {
                            ++index;
                        }
                        if (index == exponent_start)
                        {
                            return false;
                        }
                    }
                    return index == text.size() && (has_dot || has_exponent);
                }

                bool ParseInt64(const std::string& text, std::int64_t* value)
                {
                    errno = 0;
                    char* end = nullptr;
                    const long long parsed = std::strtoll(text.c_str(), &end, 10);
                    if (end == nullptr || *end != '\0' || errno == ERANGE)
                    {
                        return false;
                    }
                    *value = static_cast<std::int64_t>(parsed);
                    return true;
                }

                bool ParseDouble(const std::string& text, double* value)
                {
                    errno = 0;
                    char* end = nullptr;
                    const double parsed = std::strtod(text.c_str(), &end);
                    if (end == nullptr || *end != '\0' || errno == ERANGE || !std::isfinite(parsed))
                    {
                        return false;
                    }
                    *value = parsed;
                    return true;
                }

                bool InferValue(const std::string& raw, std::size_t line, const std::string& path,
                                ParameterValue* value, std::string* error)
                {
                    if (raw == "true")
                    {
                        *value = ParameterValue(true);
                        return true;
                    }
                    if (raw == "false")
                    {
                        *value = ParameterValue(false);
                        return true;
                    }
                    if (IsReservedWord(raw))
                    {
                        *error = ErrorAt(path, line,
                                         "unsupported YAML scalar '" + raw +
                                             "' (booleans are exactly true/false; quote a string value)");
                        return false;
                    }
                    if (LooksLikeInteger(raw))
                    {
                        std::int64_t parsed = 0;
                        if (!ParseInt64(raw, &parsed))
                        {
                            *error = ErrorAt(path, line, "integer '" + raw + "' is outside the int64 range");
                            return false;
                        }
                        *value = ParameterValue(parsed);
                        return true;
                    }
                    if (LooksLikeDouble(raw))
                    {
                        double parsed = 0.0;
                        if (!ParseDouble(raw, &parsed))
                        {
                            *error = ErrorAt(path, line, "double '" + raw + "' is outside the double range");
                            return false;
                        }
                        *value = ParameterValue(parsed);
                        return true;
                    }
                    *value = ParameterValue(raw);
                    return true;
                }

                bool IsValidKey(const std::string& key, std::size_t line, const std::string& path, std::string* error)
                {
                    if (key.empty())
                    {
                        *error = ErrorAt(path, line, "the key before ':' is empty");
                        return false;
                    }
                    static const std::string kIndicators = "-?:,[]{}#&*!|>'\"%@`";
                    if (kIndicators.find(key.front()) != std::string::npos)
                    {
                        *error = ErrorAt(path, line,
                                         "the key '" + key + "' starts with the YAML indicator '" + key.front() +
                                             "', which is not supported");
                        return false;
                    }
                    for (const char character : key)
                    {
                        if (character == '\t')
                        {
                            *error = ErrorAt(path, line, "a tab inside the key '" + key + "' is not supported");
                            return false;
                        }
                        if (static_cast<unsigned char>(character) < 0x20)
                        {
                            *error = ErrorAt(path, line, "the key contains a control character");
                            return false;
                        }
                    }
                    return true;
                }

                /// Parse the scalar that starts at text[0] as a quoted string.
                ///
                /// On success @p consumed is the index just past the closing quote; the caller
                /// still has to reject trailing non-comment characters.
                bool ParseQuoted(const std::string& text, std::size_t line, const std::string& path, std::string* value,
                                 std::size_t* consumed, std::string* error)
                {
                    const char quote = text.front();
                    std::string out;
                    std::size_t index = 1;
                    if (quote == '\'')
                    {
                        while (index < text.size())
                        {
                            if (text[index] == '\'')
                            {
                                if (index + 1 < text.size() && text[index + 1] == '\'')
                                {
                                    out += '\'';
                                    index += 2;
                                    continue;
                                }
                                *value = out;
                                *consumed = index + 1;
                                return true;
                            }
                            out += text[index];
                            ++index;
                        }
                        *error = ErrorAt(path, line, "unterminated single-quoted string");
                        return false;
                    }
                    while (index < text.size())
                    {
                        const char character = text[index];
                        if (character == '"')
                        {
                            *value = out;
                            *consumed = index + 1;
                            return true;
                        }
                        if (character != '\\')
                        {
                            out += character;
                            ++index;
                            continue;
                        }
                        if (index + 1 >= text.size())
                        {
                            *error = ErrorAt(path, line, "unterminated escape sequence in a double-quoted string");
                            return false;
                        }
                        switch (text[index + 1])
                        {
                        case '\\':
                            out += '\\';
                            break;
                        case '"':
                            out += '"';
                            break;
                        case 'n':
                            out += '\n';
                            break;
                        case 't':
                            out += '\t';
                            break;
                        case 'r':
                            out += '\r';
                            break;
                        default:
                            *error = ErrorAt(path, line,
                                             std::string("unsupported escape '\\") + text[index + 1] +
                                                 "' in a double-quoted string");
                            return false;
                        }
                        index += 2;
                    }
                    *error = ErrorAt(path, line, "unterminated double-quoted string");
                    return false;
                }

                struct ParsedEntry
                {
                    ParameterValue value;
                    std::size_t line = 0;
                };

                bool ParseText(const std::string& path, const std::string& text, std::vector<ParameterUpdate>* updates,
                               std::string* error)
                {
                    std::map<std::string, ParsedEntry> parsed;
                    std::vector<std::string> order;

                    std::istringstream lines(text);
                    std::string line;
                    std::size_t number = 0;
                    while (std::getline(lines, line))
                    {
                        ++number;
                        if (number == 1 && line.compare(0, 3, "\xEF\xBB\xBF") == 0)
                        {
                            line.erase(0, 3);
                        }
                        if (!line.empty() && line.back() == '\r')
                        {
                            line.pop_back();
                        }
                        const std::size_t first = line.find_first_not_of(" \t");
                        if (first == std::string::npos || line[first] == '#')
                        {
                            continue;
                        }
                        if (line.compare(first, 3, "---") == 0 || line.compare(first, 3, "...") == 0)
                        {
                            *error = ErrorAt(path, number,
                                             "document markers are not supported: one top-level mapping per file");
                            return false;
                        }
                        if (first > 0)
                        {
                            *error = ErrorAt(path, number,
                                             "unexpected indentation: nested mappings, sequences and multi-line "
                                             "scalars are not supported");
                            return false;
                        }
                        if (line.front() == '[' || line.front() == '{')
                        {
                            *error = ErrorAt(path, number,
                                             "flow collections are not supported: write one 'key: value' per line");
                            return false;
                        }
                        if (line.front() == '-' && (line.size() == 1 || IsSpace(line[1])))
                        {
                            *error = ErrorAt(path, number,
                                             "sequence entries are not supported: only a top-level 'key: value' "
                                             "mapping is accepted");
                            return false;
                        }

                        std::size_t colon = std::string::npos;
                        for (std::size_t index = 0; index < line.size(); ++index)
                        {
                            if (line[index] != ':')
                            {
                                continue;
                            }
                            if (index + 1 == line.size() || IsSpace(line[index + 1]) || line[index + 1] == '#')
                            {
                                colon = index;
                                break;
                            }
                        }
                        if (colon == std::string::npos)
                        {
                            *error = ErrorAt(path, number,
                                             "expected 'key: value' (a top-level line must be a mapping entry)");
                            return false;
                        }
                        std::string key = line.substr(0, colon);
                        while (!key.empty() && IsSpace(key.back()))
                        {
                            key.pop_back();
                        }
                        if (!IsValidKey(key, number, path, error))
                        {
                            return false;
                        }
                        const auto duplicate = parsed.find(key);
                        if (duplicate != parsed.end())
                        {
                            *error = ErrorAt(path, number,
                                             "duplicate key '" + key + "' (first defined on line " +
                                                 std::to_string(duplicate->second.line) + ")");
                            return false;
                        }

                        std::string rest = line.substr(colon + 1);
                        const std::size_t value_start = rest.find_first_not_of(" \t");
                        if (value_start == std::string::npos)
                        {
                            *error = ErrorAt(path, number,
                                             "'" + key +
                                                 ":' has no value (nested mappings and null values are not supported)");
                            return false;
                        }
                        rest.erase(0, value_start);
                        const char first_character = rest.front();
                        if (first_character == '#')
                        {
                            *error = ErrorAt(path, number,
                                             "'" + key +
                                                 ":' has no value (nested mappings and null values are not supported)");
                            return false;
                        }
                        if (first_character == '[' || first_character == '{')
                        {
                            *error = ErrorAt(path, number,
                                             "flow collections are not supported: write one 'key: value' per line");
                            return false;
                        }
                        if (first_character == '|' || first_character == '>')
                        {
                            *error = ErrorAt(path, number, "block scalars (| and >) are not supported");
                            return false;
                        }
                        if (first_character == '&' || first_character == '*')
                        {
                            *error = ErrorAt(path, number, "anchors and aliases (& and *) are not supported");
                            return false;
                        }
                        if (first_character == '!')
                        {
                            *error = ErrorAt(path, number, "tags (!) are not supported");
                            return false;
                        }
                        if (first_character == '-' && (rest.size() == 1 || IsSpace(rest[1])))
                        {
                            *error = ErrorAt(path, number, "sequences are not supported");
                            return false;
                        }

                        ParameterValue value;
                        if (first_character == '"' || first_character == '\'')
                        {
                            std::string quoted;
                            std::size_t consumed = 0;
                            if (!ParseQuoted(rest, number, path, &quoted, &consumed, error))
                            {
                                return false;
                            }
                            std::size_t index = consumed;
                            while (index < rest.size() && IsSpace(rest[index]))
                            {
                                ++index;
                            }
                            if (index < rest.size() && rest[index] != '#')
                            {
                                *error = ErrorAt(path, number,
                                                 "unexpected characters after the quoted value (use ' #' to start a "
                                                 "comment)");
                                return false;
                            }
                            value = ParameterValue(quoted);
                        }
                        else
                        {
                            std::size_t end = rest.size();
                            for (std::size_t index = 1; index < rest.size(); ++index)
                            {
                                if (rest[index] == '#' && IsSpace(rest[index - 1]))
                                {
                                    end = index;
                                    break;
                                }
                            }
                            std::string raw = rest.substr(0, end);
                            while (!raw.empty() && IsSpace(raw.back()))
                            {
                                raw.pop_back();
                            }
                            for (std::size_t index = 0; index < raw.size(); ++index)
                            {
                                if (raw[index] == ':' && (index + 1 == raw.size() || IsSpace(raw[index + 1])))
                                {
                                    *error = ErrorAt(path, number,
                                                     "inline mappings are not supported (quote a value that contains "
                                                     "': ')");
                                    return false;
                                }
                            }
                            if (!InferValue(raw, number, path, &value, error))
                            {
                                return false;
                            }
                        }

                        ParsedEntry entry;
                        entry.value = std::move(value);
                        entry.line = number;
                        parsed.emplace(key, std::move(entry));
                        order.push_back(key);
                    }

                    updates->clear();
                    updates->reserve(order.size());
                    for (const std::string& name : order)
                    {
                        ParameterUpdate update;
                        update.name = name;
                        update.value = parsed.at(name).value;
                        updates->push_back(std::move(update));
                    }
                    return true;
                }

            } // namespace

            bool ParseParameterFile(const std::string& path, std::vector<ParameterUpdate>* updates, std::string* error)
            {
                std::string local_error;
                std::string* sink = error != nullptr ? error : &local_error;

                struct stat status{};
                if (::stat(path.c_str(), &status) != 0)
                {
                    *sink = path + ": cannot open the file for reading";
                    return false;
                }
                if (!S_ISREG(status.st_mode))
                {
                    *sink = path + ": not a regular file";
                    return false;
                }
                std::ifstream file(path.c_str(), std::ios::in | std::ios::binary);
                if (!file.is_open())
                {
                    *sink = path + ": cannot open the file for reading";
                    return false;
                }
                std::ostringstream contents;
                contents << file.rdbuf();
                if (file.bad())
                {
                    *sink = path + ": cannot read the file";
                    return false;
                }
                return ParseText(path, contents.str(), updates, sink);
            }

        } // namespace detail
    } // namespace parameters
} // namespace astra
