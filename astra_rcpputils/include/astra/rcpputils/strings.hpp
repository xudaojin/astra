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
#ifndef ASTRA_RCPPUTILS_STRINGS_HPP_
#define ASTRA_RCPPUTILS_STRINGS_HPP_

#include <cctype>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace astra::rcpputils
{

    /// Split @p input at every occurrence of @p delimiter.
    ///
    /// Empty segments are preserved, so the result always holds
    /// count(delimiter) + 1 elements and split("") yields a single empty string.
    /// The delimiter is a character, not a string: split("a::b", ':') returns
    /// {"a", "", "b"}.
    inline std::vector<std::string> split(const std::string& input, char delimiter)
    {
        std::vector<std::string> parts;
        std::string::size_type begin = 0;
        while (true)
        {
            const std::string::size_type end = input.find(delimiter, begin);
            if (end == std::string::npos)
            {
                parts.push_back(input.substr(begin));
                return parts;
            }
            parts.push_back(input.substr(begin, end - begin));
            begin = end + 1;
        }
    }

    /// Concatenate @p parts with @p delimiter between consecutive elements.
    ///
    /// An empty list yields an empty string; no delimiter is added before the first
    /// or after the last element.
    inline std::string join(const std::vector<std::string>& parts, const std::string& delimiter)
    {
        if (parts.empty())
        {
            return std::string();
        }
        std::string result = parts.front();
        for (std::size_t index = 1; index < parts.size(); ++index)
        {
            result += delimiter;
            result += parts[index];
        }
        return result;
    }

    /// Return a copy of @p text with leading and trailing whitespace removed.
    ///
    /// Whitespace is what std::isspace reports for the C locale: space, tab, line
    /// feed, vertical tab, form feed and carriage return.
    inline std::string trim(const std::string& text)
    {
        std::string::size_type begin = 0;
        std::string::size_type end = text.size();
        while (begin < end && std::isspace(static_cast<unsigned char>(text[begin])) != 0)
        {
            ++begin;
        }
        while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1])) != 0)
        {
            --end;
        }
        return text.substr(begin, end - begin);
    }

    /// Return a copy of @p text with leading whitespace removed.
    inline std::string ltrim(const std::string& text)
    {
        std::string::size_type begin = 0;
        while (begin < text.size() && std::isspace(static_cast<unsigned char>(text[begin])) != 0)
        {
            ++begin;
        }
        return text.substr(begin);
    }

    /// Return a copy of @p text with trailing whitespace removed.
    inline std::string rtrim(const std::string& text)
    {
        std::string::size_type end = text.size();
        while (end > 0 && std::isspace(static_cast<unsigned char>(text[end - 1])) != 0)
        {
            --end;
        }
        return text.substr(0, end);
    }

    /// Replace every non-overlapping occurrence of @p from in @p text with @p to.
    ///
    /// A no-op when @p from is empty. Replacements are found left to right and do
    /// not overlap, so replacing "a" with "aa" in "aaa" yields "aaaaaa".
    inline void find_and_replace(std::string& text, const std::string& from, const std::string& to)
    {
        if (from.empty())
        {
            return;
        }
        std::string::size_type position = 0;
        while ((position = text.find(from, position)) != std::string::npos)
        {
            text.replace(position, from.size(), to);
            position += to.size();
        }
    }

    /// Return whether @p text begins with @p prefix. An empty prefix matches.
    inline bool starts_with(std::string_view text, std::string_view prefix)
    {
        return text.size() >= prefix.size() && text.compare(0, prefix.size(), prefix) == 0;
    }

    /// Return whether @p text ends with @p suffix. An empty suffix matches.
    inline bool ends_with(std::string_view text, std::string_view suffix)
    {
        return text.size() >= suffix.size() && text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
    }

} // namespace astra::rcpputils

#endif // ASTRA_RCPPUTILS_STRINGS_HPP_
