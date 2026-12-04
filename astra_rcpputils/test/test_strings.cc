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

#include <string>
#include <string_view>
#include <vector>

#include "astra/rcpputils/strings.hpp"

namespace rcpputils = astra::rcpputils;

TEST(StringsTest, SplitKeepsEveryEmptySegment)
{
    EXPECT_EQ((std::vector<std::string>{""}), rcpputils::split("", ','));
    EXPECT_EQ((std::vector<std::string>{"", ""}), rcpputils::split(",", ','));
    EXPECT_EQ((std::vector<std::string>{"a"}), rcpputils::split("a", ','));
    EXPECT_EQ((std::vector<std::string>{"", "a", "", "b", ""}), rcpputils::split(",a,,b,", ','));
}

TEST(StringsTest, SplitPreservesInnerWhitespaceAndOtherDelimiters)
{
    EXPECT_EQ((std::vector<std::string>{"a b", "c d"}), rcpputils::split("a b|c d", '|'));
    EXPECT_EQ((std::vector<std::string>{"a:b"}), rcpputils::split("a:b", ','));
}

TEST(StringsTest, SplitAndJoinRoundTrip)
{
    for (const std::string& text : {"", "a", "a,b", "a,,b", ",,", "a b,c d"})
    {
        EXPECT_EQ(text, rcpputils::join(rcpputils::split(text, ','), ",")) << text;
    }
}

TEST(StringsTest, JoinHandlesEmptyAndSingleElement)
{
    EXPECT_EQ("", rcpputils::join({}, ","));
    EXPECT_EQ("only", rcpputils::join({"only"}, ","));
    EXPECT_EQ("a, b", rcpputils::join({"a", "b"}, ", "));
    EXPECT_EQ("abc", rcpputils::join({"a", "b", "c"}, ""));
}

TEST(StringsTest, TrimVariants)
{
    const std::string text = " \t\n astra core \r\n ";
    EXPECT_EQ("astra core", rcpputils::trim(text));
    EXPECT_EQ("astra core \r\n ", rcpputils::ltrim(text));
    EXPECT_EQ(" \t\n astra core", rcpputils::rtrim(text));
    EXPECT_EQ("", rcpputils::trim("   "));
    EXPECT_EQ("", rcpputils::trim(""));
    EXPECT_EQ("keep", rcpputils::trim("keep"));
    EXPECT_EQ("a  b", rcpputils::trim(" a  b "));
}

TEST(StringsTest, FindAndReplaceReplacesEveryOccurrence)
{
    std::string text = "one two one two one";
    rcpputils::find_and_replace(text, "one", "1");
    EXPECT_EQ("1 two 1 two 1", text);

    std::string growing = "aaa";
    rcpputils::find_and_replace(growing, "a", "aa");
    EXPECT_EQ("aaaaaa", growing);

    std::string erased = "a-b-c";
    rcpputils::find_and_replace(erased, "-", "");
    EXPECT_EQ("abc", erased);
}

TEST(StringsTest, FindAndReplaceEmptyFromIsANoOp)
{
    std::string text = "unchanged";
    rcpputils::find_and_replace(text, "", "X");
    EXPECT_EQ("unchanged", text);
    rcpputils::find_and_replace(text, "missing", "X");
    EXPECT_EQ("unchanged", text);
}

TEST(StringsTest, StartsAndEndsWithUseStringViewSemantics)
{
    EXPECT_TRUE(rcpputils::starts_with("astra_rcpputils", "astra"));
    EXPECT_FALSE(rcpputils::starts_with("astra", "astra_rcpputils"));
    EXPECT_TRUE(rcpputils::starts_with("astra", ""));
    EXPECT_TRUE(rcpputils::ends_with("libastra_rcpputils.so", ".so"));
    EXPECT_FALSE(rcpputils::ends_with(".so", "libastra_rcpputils.so"));
    EXPECT_TRUE(rcpputils::ends_with("astra", ""));

    const std::string_view view("astra/rcpputils/strings.hpp");
    EXPECT_TRUE(rcpputils::starts_with(view, "astra/"));
    EXPECT_TRUE(rcpputils::ends_with(view, ".hpp"));
    EXPECT_FALSE(rcpputils::ends_with(view, ".hpp "));
}
