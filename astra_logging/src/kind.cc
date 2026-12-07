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
#include "astra/logging/kind.hpp"

#include <cctype>
#include <string>

namespace astra::logging
{

    const char* to_string(Kind kind)
    {
        switch (kind)
        {
        case Kind::Trace:
            return "TRACE";
        case Kind::Debug:
            return "DEBUG";
        case Kind::Info:
            return "INFO";
        case Kind::Warn:
            return "WARN";
        case Kind::Error:
            return "ERROR";
        case Kind::Fatal:
            return "FATAL";
        }
        return "UNKNOWN";
    }

    bool parse_kind(const std::string& text, Kind* kind)
    {
        if (kind == nullptr)
        {
            return false;
        }
        std::string upper;
        upper.reserve(text.size());
        for (const char character : text)
        {
            upper.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(character))));
        }
        for (int index = 0; index < kKindCount; ++index)
        {
            const Kind candidate = static_cast<Kind>(index);
            if (upper == to_string(candidate))
            {
                *kind = candidate;
                return true;
            }
        }
        return false;
    }

} // namespace astra::logging
