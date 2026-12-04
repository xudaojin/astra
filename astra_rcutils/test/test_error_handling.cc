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

#include <atomic>
#include <cstddef>
#include <cstring>
#include <set>
#include <string>
#include <thread>

#include "astra/rcutils/error_handling.hpp"

namespace
{

    astra_rcutils_ret_t fail_with_macro(int value)
    {
        if (value < 0)
        {
            ASTRA_RCUTILS_SET_ERROR_AND_RETURN(ASTRA_RCUTILS_RET_INVALID_ARGUMENT, "negative value %d", value);
        }
        return ASTRA_RCUTILS_RET_OK;
    }

    bool message_contains(const char* needle)
    {
        const astra_rcutils_error_state_t* state = astra_rcutils_get_error_state();
        return state != nullptr && state->message != nullptr && std::strstr(state->message, needle) != nullptr;
    }

} // namespace

TEST(ErrorHandlingTest, LazyInitialization)
{
    const astra_rcutils_error_state_t* main_state = astra_rcutils_get_error_state();
    ASSERT_NE(nullptr, main_state);

    bool other_thread_ok = false;
    std::thread worker(
        [&other_thread_ok]()
        {
            const astra_rcutils_error_state_t* state = astra_rcutils_get_error_state();
            other_thread_ok = state != nullptr && state->message == nullptr;
            astra_rcutils_reset_error_state();
        });
    worker.join();
    EXPECT_TRUE(other_thread_ok);
}

TEST(ErrorHandlingTest, SetGetReset)
{
    astra_rcutils_initialize_error_handling(ASTRA_RCUTILS_RET_OK);
    EXPECT_EQ(nullptr, astra_rcutils_get_error_state()->message);

    astra_rcutils_set_error_state_with_ret(ASTRA_RCUTILS_RET_BAD_ALLOC, __FILE__, __LINE__,
                                           "allocation of %d bytes failed", 42);
    const astra_rcutils_error_state_t* state = astra_rcutils_get_error_state();
    ASSERT_NE(nullptr, state);
    EXPECT_EQ(1, state->version);
    EXPECT_EQ(static_cast<size_t>(1024), state->message_capacity);
    ASSERT_NE(nullptr, state->message);
    EXPECT_NE(nullptr, std::strstr(state->message, "allocation of 42 bytes failed"));
    EXPECT_NE(nullptr, std::strstr(state->message, "test_error_handling.cc"));

    astra_rcutils_reset_error_state();
    EXPECT_EQ(nullptr, astra_rcutils_get_error_state()->message);
    EXPECT_EQ(static_cast<size_t>(0), astra_rcutils_get_error_state()->message_capacity);
}

TEST(ErrorHandlingTest, ThreadIsolation)
{
    astra_rcutils_reset_error_state();
    std::atomic<bool> first_ready{false};
    std::atomic<bool> second_ready{false};
    std::atomic<bool> first_ok{false};
    std::atomic<bool> second_ok{false};

    std::thread first(
        [&]()
        {
            ASTRA_RCUTILS_SET_ERROR("first thread error");
            first_ready.store(true);
            while (!second_ready.load())
            {
                std::this_thread::yield();
            }
            const astra_rcutils_error_state_t* state = astra_rcutils_get_error_state();
            const bool has_own = state != nullptr && state->message != nullptr &&
                std::strstr(state->message, "first thread error") != nullptr;
            const bool has_foreign = state != nullptr && state->message != nullptr &&
                std::strstr(state->message, "second thread error") != nullptr;
            first_ok.store(has_own && !has_foreign);
        });

    std::thread second(
        [&]()
        {
            ASTRA_RCUTILS_SET_ERROR("second thread error");
            second_ready.store(true);
            while (!first_ready.load())
            {
                std::this_thread::yield();
            }
            const astra_rcutils_error_state_t* state = astra_rcutils_get_error_state();
            const bool has_own = state != nullptr && state->message != nullptr &&
                std::strstr(state->message, "second thread error") != nullptr;
            const bool has_foreign = state != nullptr && state->message != nullptr &&
                std::strstr(state->message, "first thread error") != nullptr;
            second_ok.store(has_own && !has_foreign);
        });

    first.join();
    second.join();
    EXPECT_TRUE(first_ok.load());
    EXPECT_TRUE(second_ok.load());
    EXPECT_EQ(nullptr, astra_rcutils_get_error_state()->message);
}

TEST(ErrorHandlingTest, MessageTruncation)
{
    astra_rcutils_reset_error_state();
    const std::string long_text(4000, 'x');
    astra_rcutils_set_error_state("%s", long_text.c_str());
    const astra_rcutils_error_state_t* state = astra_rcutils_get_error_state();
    ASSERT_NE(nullptr, state->message);
    EXPECT_EQ(static_cast<size_t>(1023), std::strlen(state->message));
    EXPECT_EQ(static_cast<size_t>(1024), state->message_capacity);
}

TEST(ErrorHandlingTest, SuccessRetClearsState)
{
    astra_rcutils_initialize_error_handling(ASTRA_RCUTILS_RET_OK);
    ASTRA_RCUTILS_SET_ERROR("some failure");
    ASSERT_NE(nullptr, astra_rcutils_get_error_state()->message);

    astra_rcutils_set_error_state_with_ret(ASTRA_RCUTILS_RET_OK, __FILE__, __LINE__, "not an error");
    EXPECT_EQ(nullptr, astra_rcutils_get_error_state()->message);

    astra_rcutils_initialize_error_handling(ASTRA_RCUTILS_RET_UNSUPPORTED);
    astra_rcutils_set_error_state_with_ret(ASTRA_RCUTILS_RET_UNSUPPORTED, __FILE__, __LINE__, "treated as success");
    EXPECT_EQ(nullptr, astra_rcutils_get_error_state()->message);
    astra_rcutils_set_error_state_with_ret(ASTRA_RCUTILS_RET_ERROR, __FILE__, __LINE__, "real failure");
    EXPECT_TRUE(message_contains("real failure"));
    astra_rcutils_initialize_error_handling(ASTRA_RCUTILS_RET_OK);
}

TEST(ErrorHandlingTest, MacroRecordsFileLineAndReturn)
{
    astra_rcutils_reset_error_state();
    ASTRA_RCUTILS_SET_ERROR("macro message %d", 7);
    EXPECT_TRUE(message_contains("macro message 7"));
    EXPECT_TRUE(message_contains("test_error_handling.cc"));

    astra_rcutils_reset_error_state();
    EXPECT_EQ(ASTRA_RCUTILS_RET_INVALID_ARGUMENT, fail_with_macro(-1));
    EXPECT_TRUE(message_contains("negative value -1"));
    EXPECT_EQ(ASTRA_RCUTILS_RET_OK, fail_with_macro(1));
}

TEST(ErrorHandlingTest, NullFormatDoesNotCrash)
{
    astra_rcutils_reset_error_state();
    astra_rcutils_set_error_state(nullptr);
    const astra_rcutils_error_state_t* state = astra_rcutils_get_error_state();
    ASSERT_NE(nullptr, state->message);
    EXPECT_NE(nullptr, std::strstr(state->message, "null format string"));
}

TEST(ErrorHandlingTest, RetToStringCoversAllValues)
{
    std::set<std::string> names;
    for (int i = 0; i < static_cast<int>(ASTRA_RCUTILS_RET_COUNT); ++i)
    {
        const char* name = astra_rcutils_ret_to_string(static_cast<astra_rcutils_ret_t>(i));
        ASSERT_NE(nullptr, name);
        const std::string text(name);
        EXPECT_FALSE(text.empty());
        EXPECT_NE(std::string::npos, text.find("ASTRA_RCUTILS_RET_"));
        EXPECT_NE(std::string("ASTRA_RCUTILS_RET_UNKNOWN"), text);
        names.insert(text);
    }
    EXPECT_EQ(static_cast<size_t>(ASTRA_RCUTILS_RET_COUNT), names.size());
    EXPECT_STREQ("ASTRA_RCUTILS_RET_OK", astra_rcutils_ret_to_string(ASTRA_RCUTILS_RET_OK));
    EXPECT_STREQ("ASTRA_RCUTILS_RET_BAD_ALLOC", astra_rcutils_ret_to_string(ASTRA_RCUTILS_RET_BAD_ALLOC));
    EXPECT_STREQ("ASTRA_RCUTILS_RET_UNKNOWN", astra_rcutils_ret_to_string(ASTRA_RCUTILS_RET_COUNT));
    EXPECT_STREQ("ASTRA_RCUTILS_RET_UNKNOWN", astra_rcutils_ret_to_string(static_cast<astra_rcutils_ret_t>(999)));
}
