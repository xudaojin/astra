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

#include <stdexcept>
#include <string>

#include "astra/rcpputils/exceptions.hpp"
#include "astra/rcutils/allocator.hpp"
#include "astra/rcutils/error_handling.hpp"
#include "astra/rcutils/string.hpp"
#include "astra/rcutils/types.hpp"

namespace rcpputils = astra::rcpputils;

TEST(ExceptionsTest, MessageContainsRetNameAndErrorStateText)
{
    astra_rcutils_set_error_state_with_ret(ASTRA_RCUTILS_RET_BAD_ALLOC, "exceptions_test.cc", 7,
                                           "astra_rcutils_strdup: failed to allocate 8 bytes");
    try
    {
        rcpputils::throw_from_rcutils_ret(ASTRA_RCUTILS_RET_BAD_ALLOC);
        FAIL() << "throw_from_rcutils_ret must always throw";
    }
    catch (const std::runtime_error& error)
    {
        const std::string message = error.what();
        EXPECT_EQ(0u, message.rfind("ASTRA_RCUTILS_RET_BAD_ALLOC: ", 0)) << message;
        EXPECT_NE(std::string::npos, message.find("exceptions_test.cc:7")) << message;
        EXPECT_NE(std::string::npos, message.find("astra_rcutils_strdup: failed to allocate 8 bytes")) << message;
    }
}

TEST(ExceptionsTest, MissingErrorStateIsNamed)
{
    astra_rcutils_reset_error_state();
    try
    {
        rcpputils::throw_from_rcutils_ret(ASTRA_RCUTILS_RET_ERROR);
        FAIL() << "throw_from_rcutils_ret must always throw";
    }
    catch (const std::runtime_error& error)
    {
        EXPECT_EQ("ASTRA_RCUTILS_RET_ERROR: <no error state set>", std::string(error.what()));
    }
}

TEST(ExceptionsTest, ThrowFromOkStillThrows)
{
    astra_rcutils_reset_error_state();
    try
    {
        rcpputils::throw_from_rcutils_ret(ASTRA_RCUTILS_RET_OK);
        FAIL() << "throw_from_rcutils_ret must not return";
    }
    catch (const std::runtime_error& error)
    {
        EXPECT_EQ(0u, std::string(error.what()).rfind("ASTRA_RCUTILS_RET_OK: ", 0)) << error.what();
    }
}

TEST(ExceptionsTest, ErrorStateSurvivesTheThrow)
{
    astra_rcutils_set_error_state_with_ret(ASTRA_RCUTILS_RET_TIMEOUT, "exceptions_test.cc", 11, "probe timeout");
    EXPECT_THROW(rcpputils::throw_from_rcutils_ret(ASTRA_RCUTILS_RET_TIMEOUT), std::runtime_error);
    const astra_rcutils_error_state_t* state = astra_rcutils_get_error_state();
    ASSERT_NE(nullptr, state);
    ASSERT_NE(nullptr, state->message);
    EXPECT_NE(std::string::npos, std::string(state->message).find("probe timeout"));
}

TEST(ExceptionsTest, EnsureOkIgnoresSuccess)
{
    astra_rcutils_reset_error_state();
    EXPECT_NO_THROW(rcpputils::ensure_ok(ASTRA_RCUTILS_RET_OK));
}

TEST(ExceptionsTest, EnsureOkThrowsWithTheRealErrorState)
{
    const astra_rcutils_allocator_t allocator = astra_rcutils_get_default_allocator();
    char* out = nullptr;
    const astra_rcutils_ret_t ret = astra_rcutils_strdup(nullptr, &allocator, &out);
    ASSERT_EQ(ASTRA_RCUTILS_RET_NULL_ARGUMENT, ret);
    ASSERT_EQ(nullptr, out);

    try
    {
        rcpputils::ensure_ok(ret);
        FAIL() << "ensure_ok must throw for a failed return code";
    }
    catch (const std::runtime_error& error)
    {
        const std::string message = error.what();
        EXPECT_EQ(0u, message.rfind("ASTRA_RCUTILS_RET_NULL_ARGUMENT: ", 0)) << message;
        EXPECT_NE(std::string::npos, message.find("astra_rcutils_strdup")) << message;
    }
}
