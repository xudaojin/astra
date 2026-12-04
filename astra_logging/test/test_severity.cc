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

#include "astra/logging/severity.hpp"

namespace logging = astra::logging;

TEST(SeverityTest, ToStringCoversEveryLevel)
{
    EXPECT_STREQ("TRACE", logging::to_string(logging::Severity::Trace));
    EXPECT_STREQ("DEBUG", logging::to_string(logging::Severity::Debug));
    EXPECT_STREQ("INFO", logging::to_string(logging::Severity::Info));
    EXPECT_STREQ("WARN", logging::to_string(logging::Severity::Warn));
    EXPECT_STREQ("ERROR", logging::to_string(logging::Severity::Error));
    EXPECT_STREQ("FATAL", logging::to_string(logging::Severity::Fatal));
    EXPECT_STREQ("UNKNOWN", logging::to_string(static_cast<logging::Severity>(42)));
    EXPECT_STREQ("UNKNOWN", logging::to_string(static_cast<logging::Severity>(-1)));
}

TEST(SeverityTest, SeverityCountMatchesEnumeration)
{
    EXPECT_EQ(6, logging::kSeverityCount);
    EXPECT_EQ(logging::kSeverityCount - 1, static_cast<int>(logging::Severity::Fatal));
}

TEST(SeverityTest, ParseRoundtrip)
{
    for (int index = 0; index < logging::kSeverityCount; ++index)
    {
        const logging::Severity severity = static_cast<logging::Severity>(index);
        logging::Severity parsed = logging::Severity::Fatal;
        ASSERT_TRUE(logging::parse_severity(logging::to_string(severity), &parsed));
        EXPECT_EQ(severity, parsed);

        std::string lower = logging::to_string(severity);
        for (char& character : lower)
        {
            character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
        }
        parsed = logging::Severity::Fatal;
        ASSERT_TRUE(logging::parse_severity(lower, &parsed));
        EXPECT_EQ(severity, parsed);
    }
}

TEST(SeverityTest, ParseRejectsUnknownTextAndLeavesTargetUntouched)
{
    logging::Severity parsed = logging::Severity::Info;
    EXPECT_FALSE(logging::parse_severity("", &parsed));
    EXPECT_FALSE(logging::parse_severity("WARNING", &parsed));
    EXPECT_FALSE(logging::parse_severity("verbose", &parsed));
    EXPECT_FALSE(logging::parse_severity(" INFO", &parsed));
    EXPECT_EQ(logging::Severity::Info, parsed);
}

TEST(SeverityTest, ParseRejectsNullTarget) { EXPECT_FALSE(logging::parse_severity("INFO", nullptr)); }

TEST(SeverityTest, LevelOrderIsMonotonic)
{
    EXPECT_LT(static_cast<int>(logging::Severity::Trace), static_cast<int>(logging::Severity::Debug));
    EXPECT_LT(static_cast<int>(logging::Severity::Debug), static_cast<int>(logging::Severity::Info));
    EXPECT_LT(static_cast<int>(logging::Severity::Info), static_cast<int>(logging::Severity::Warn));
    EXPECT_LT(static_cast<int>(logging::Severity::Warn), static_cast<int>(logging::Severity::Error));
    EXPECT_LT(static_cast<int>(logging::Severity::Error), static_cast<int>(logging::Severity::Fatal));
}
