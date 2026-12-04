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

#include "astra/rcpputils/asserts.hpp"
#include "astra/rcutils/error_handling.hpp"
#include "astra/rcutils/types.hpp"

#if !defined(ASTRA_CHECK) || !defined(ASTRA_CHECK_OK)
#error "ASTRA_CHECK and ASTRA_CHECK_OK must always be defined (never compiled out)"
#endif

namespace rcpputils = astra::rcpputils;

TEST(AssertsTest, CheckPassesWhenTheConditionHolds)
{
    ASTRA_CHECK(2 + 2 == 4, "arithmetic is broken");
    ASTRA_CHECK(true, "true is false");
    ASTRA_CHECK_OK(ASTRA_RCUTILS_RET_OK);
    SUCCEED();
}

TEST(AssertsTest, FailureAbortsWithFileLineConditionAndMessage)
{
    EXPECT_DEATH(
        { ASTRA_CHECK(1 == 2, "arithmetic is broken"); },
        "test_asserts\\.cc:[0-9]+: ASTRA_CHECK failed: 1 == 2: arithmetic is broken");
}

TEST(AssertsTest, MessageMayBeAStreamExpression)
{
    EXPECT_DEATH({ ASTRA_CHECK(1 == 2, "value=" << 42); }, "value=42");
}

TEST(AssertsTest, CheckOkAbortsWithRetNameAndErrorState)
{
    EXPECT_DEATH(
        {
            astra_rcutils_set_error_state_with_ret(ASTRA_RCUTILS_RET_BAD_ALLOC, "asserts_setup.cc", 3,
                                                   "astra_rcutils_strdup: allocation failed");
            ASTRA_CHECK_OK(ASTRA_RCUTILS_RET_BAD_ALLOC);
        },
        "ASTRA_RCUTILS_RET_BAD_ALLOC: asserts_setup\\.cc:3: astra_rcutils_strdup: allocation failed");
}

TEST(AssertsTest, CheckOkPassesForEverySuccessValue)
{
    astra_rcutils_reset_error_state();
    ASTRA_CHECK_OK(ASTRA_RCUTILS_RET_OK);
    SUCCEED();
}
