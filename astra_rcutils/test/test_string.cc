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

#include <cstring>
#include <string>

#include "astra/rcutils/allocator.hpp"
#include "astra/rcutils/error_handling.hpp"
#include "astra/rcutils/string.hpp"
#include "test/test_util.hpp"

namespace
{

    bool state_message_contains(const char* needle)
    {
        const astra_rcutils_error_state_t* state = astra_rcutils_get_error_state();
        return state != nullptr && state->message != nullptr && std::strstr(state->message, needle) != nullptr;
    }

} // namespace

TEST(StringTest, StrdupAndStrndup)
{
    const astra_rcutils_allocator_t allocator = astra_rcutils_get_default_allocator();

    char* duplicated = nullptr;
    ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_strdup("hello", &allocator, &duplicated));
    ASSERT_NE(nullptr, duplicated);
    EXPECT_STREQ("hello", duplicated);
    astra_rcutils_deallocate(duplicated, &allocator);

    char* prefix = nullptr;
    ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_strndup("hello", 3, &allocator, &prefix));
    ASSERT_NE(nullptr, prefix);
    EXPECT_STREQ("hel", prefix);
    astra_rcutils_deallocate(prefix, &allocator);

    char* empty = nullptr;
    ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_strndup("hello", 0, &allocator, &empty));
    ASSERT_NE(nullptr, empty);
    EXPECT_STREQ("", empty);
    astra_rcutils_deallocate(empty, &allocator);

    char* whole = nullptr;
    ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_strndup("hi", 100, &allocator, &whole));
    ASSERT_NE(nullptr, whole);
    EXPECT_STREQ("hi", whole);
    astra_rcutils_deallocate(whole, &allocator);
}

TEST(StringTest, StrdupNullArguments)
{
    const astra_rcutils_allocator_t allocator = astra_rcutils_get_default_allocator();
    char* out = reinterpret_cast<char*>(0x1);
    astra_rcutils_reset_error_state();
    EXPECT_EQ(ASTRA_RCUTILS_RET_NULL_ARGUMENT, astra_rcutils_strdup(nullptr, &allocator, &out));
    EXPECT_EQ(nullptr, out);
    ASSERT_NE(nullptr, astra_rcutils_get_error_state()->message);

    out = nullptr;
    EXPECT_EQ(ASTRA_RCUTILS_RET_NULL_ARGUMENT, astra_rcutils_strdup("x", nullptr, &out));
    EXPECT_EQ(ASTRA_RCUTILS_RET_NULL_ARGUMENT, astra_rcutils_strdup("x", &allocator, nullptr));

    const astra_rcutils_allocator_t zero = astra_rcutils_get_zero_initialized_allocator();
    out = nullptr;
    EXPECT_EQ(ASTRA_RCUTILS_RET_INVALID_ARGUMENT, astra_rcutils_strdup("x", &zero, &out));
    EXPECT_EQ(nullptr, out);
}

TEST(StringTest, SnprintfSuccessAndTruncation)
{
    astra_rcutils_reset_error_state();
    char buffer[16];
    ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_snprintf(buffer, sizeof(buffer), "%s-%d", "abc", 7));
    EXPECT_STREQ("abc-7", buffer);

    char small[4];
    EXPECT_EQ(ASTRA_RCUTILS_RET_BUFFER_TOO_SMALL, astra_rcutils_snprintf(small, sizeof(small), "%s", "abcdef"));
    EXPECT_STREQ("abc", small);
    EXPECT_TRUE(state_message_contains("truncated"));

    EXPECT_EQ(ASTRA_RCUTILS_RET_INVALID_ARGUMENT, astra_rcutils_snprintf(buffer, 0, "%s", "x"));
    EXPECT_EQ(ASTRA_RCUTILS_RET_NULL_ARGUMENT, astra_rcutils_snprintf(nullptr, sizeof(buffer), "%s", "x"));
    EXPECT_EQ(ASTRA_RCUTILS_RET_NULL_ARGUMENT, astra_rcutils_snprintf(buffer, sizeof(buffer), nullptr));
}

TEST(StringTest, FormatString)
{
    const astra_rcutils_allocator_t allocator = astra_rcutils_get_default_allocator();
    char* formatted = nullptr;
    ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_format_string(&allocator, &formatted, "%s=%d", "answer", 42));
    ASSERT_NE(nullptr, formatted);
    EXPECT_STREQ("answer=42", formatted);
    EXPECT_EQ(static_cast<size_t>(9), std::strlen(formatted));
    astra_rcutils_deallocate(formatted, &allocator);

    char* invalid = reinterpret_cast<char*>(0x1);
    EXPECT_EQ(ASTRA_RCUTILS_RET_NULL_ARGUMENT, astra_rcutils_format_string(nullptr, &invalid, "x"));
    EXPECT_EQ(nullptr, invalid);
}

TEST(StringTest, AllocationFailureIsReported)
{
    const astra_rcutils_allocator_t failing = astra_rcutils_test::make_failing_allocator();

    char* out = reinterpret_cast<char*>(0x1);
    astra_rcutils_reset_error_state();
    EXPECT_EQ(ASTRA_RCUTILS_RET_BAD_ALLOC, astra_rcutils_strdup("x", &failing, &out));
    EXPECT_EQ(nullptr, out);
    EXPECT_TRUE(state_message_contains("failed to allocate"));

    out = reinterpret_cast<char*>(0x1);
    EXPECT_EQ(ASTRA_RCUTILS_RET_BAD_ALLOC, astra_rcutils_format_string(&failing, &out, "x"));
    EXPECT_EQ(nullptr, out);
}
