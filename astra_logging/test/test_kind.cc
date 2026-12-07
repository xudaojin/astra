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
#include <gtest/gtest.h>

#include <cctype>
#include <string>

#include "astra/logging/kind.hpp"

namespace logging = astra::logging;

TEST(KindTest, ToStringCoversEveryLevel)
{
    EXPECT_STREQ("TRACE", logging::to_string(logging::Kind::Trace));
    EXPECT_STREQ("DEBUG", logging::to_string(logging::Kind::Debug));
    EXPECT_STREQ("INFO", logging::to_string(logging::Kind::Info));
    EXPECT_STREQ("WARN", logging::to_string(logging::Kind::Warn));
    EXPECT_STREQ("ERROR", logging::to_string(logging::Kind::Error));
    EXPECT_STREQ("FATAL", logging::to_string(logging::Kind::Fatal));
    EXPECT_STREQ("UNKNOWN", logging::to_string(static_cast<logging::Kind>(42)));
    EXPECT_STREQ("UNKNOWN", logging::to_string(static_cast<logging::Kind>(-1)));
}

TEST(KindTest, KindCountMatchesEnumeration)
{
    EXPECT_EQ(6, logging::kKindCount);
    EXPECT_EQ(logging::kKindCount - 1, static_cast<int>(logging::Kind::Fatal));
}

TEST(KindTest, ParseRoundtrip)
{
    for (int index = 0; index < logging::kKindCount; ++index)
    {
        const logging::Kind kind = static_cast<logging::Kind>(index);
        logging::Kind parsed = logging::Kind::Fatal;
        ASSERT_TRUE(logging::parse_kind(logging::to_string(kind), &parsed));
        EXPECT_EQ(kind, parsed);

        std::string lower = logging::to_string(kind);
        for (char& character : lower)
        {
            character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
        }
        parsed = logging::Kind::Fatal;
        ASSERT_TRUE(logging::parse_kind(lower, &parsed));
        EXPECT_EQ(kind, parsed);
    }
}

TEST(KindTest, ParseRejectsUnknownTextAndLeavesTargetUntouched)
{
    logging::Kind parsed = logging::Kind::Info;
    EXPECT_FALSE(logging::parse_kind("", &parsed));
    EXPECT_FALSE(logging::parse_kind("WARNING", &parsed));
    EXPECT_FALSE(logging::parse_kind("verbose", &parsed));
    EXPECT_FALSE(logging::parse_kind(" INFO", &parsed));
    EXPECT_EQ(logging::Kind::Info, parsed);
}

TEST(KindTest, ParseRejectsNullTarget) { EXPECT_FALSE(logging::parse_kind("INFO", nullptr)); }

TEST(KindTest, LevelOrderIsMonotonic)
{
    EXPECT_LT(static_cast<int>(logging::Kind::Trace), static_cast<int>(logging::Kind::Debug));
    EXPECT_LT(static_cast<int>(logging::Kind::Debug), static_cast<int>(logging::Kind::Info));
    EXPECT_LT(static_cast<int>(logging::Kind::Info), static_cast<int>(logging::Kind::Warn));
    EXPECT_LT(static_cast<int>(logging::Kind::Warn), static_cast<int>(logging::Kind::Error));
    EXPECT_LT(static_cast<int>(logging::Kind::Error), static_cast<int>(logging::Kind::Fatal));
}
