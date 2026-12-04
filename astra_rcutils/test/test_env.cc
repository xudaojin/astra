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

#include <cstdlib>
#include <cstring>

#include "astra/rcutils/allocator.hpp"
#include "astra/rcutils/env.hpp"
#include "astra/rcutils/error_handling.hpp"

namespace
{

    const char* const kVariableName = "ASTRA_RCUTILS_TEST_ENV_VARIABLE";
    const char* const kMissingName = "ASTRA_RCUTILS_TEST_SURELY_MISSING_VARIABLE";

    const astra_rcutils_allocator_t& default_allocator()
    {
        static const astra_rcutils_allocator_t allocator = astra_rcutils_get_default_allocator();
        return allocator;
    }

} // namespace

TEST(EnvTest, MissingVariableReturnsOkAndNull)
{
    ::unsetenv(kMissingName);
    char* value = reinterpret_cast<char*>(0x1);
    astra_rcutils_reset_error_state();
    EXPECT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_get_env(kMissingName, &default_allocator(), &value));
    EXPECT_EQ(nullptr, value);
    EXPECT_EQ(nullptr, astra_rcutils_get_error_state()->message);
}

TEST(EnvTest, PresentAndEmptyValues)
{
    ASSERT_EQ(0, ::setenv(kVariableName, "astra-value", 1));
    char* value = nullptr;
    ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_get_env(kVariableName, &default_allocator(), &value));
    ASSERT_NE(nullptr, value);
    EXPECT_STREQ("astra-value", value);
    astra_rcutils_deallocate(value, &default_allocator());

    ASSERT_EQ(0, ::setenv(kVariableName, "", 1));
    value = nullptr;
    ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_get_env(kVariableName, &default_allocator(), &value));
    ASSERT_NE(nullptr, value);
    EXPECT_EQ('\0', value[0]);
    astra_rcutils_deallocate(value, &default_allocator());

    ::unsetenv(kVariableName);
}

TEST(EnvTest, InvalidArguments)
{
    char* value = nullptr;
    astra_rcutils_reset_error_state();
    EXPECT_EQ(ASTRA_RCUTILS_RET_NULL_ARGUMENT, astra_rcutils_get_env(nullptr, &default_allocator(), &value));
    EXPECT_EQ(ASTRA_RCUTILS_RET_INVALID_ARGUMENT, astra_rcutils_get_env("", &default_allocator(), &value));
    EXPECT_EQ(ASTRA_RCUTILS_RET_NULL_ARGUMENT, astra_rcutils_get_env(kVariableName, nullptr, &value));
    EXPECT_EQ(ASTRA_RCUTILS_RET_NULL_ARGUMENT, astra_rcutils_get_env(kVariableName, &default_allocator(), nullptr));

    const astra_rcutils_allocator_t zero = astra_rcutils_get_zero_initialized_allocator();
    EXPECT_EQ(ASTRA_RCUTILS_RET_INVALID_ARGUMENT, astra_rcutils_get_env(kVariableName, &zero, &value));
    EXPECT_EQ(nullptr, value);
    EXPECT_NE(nullptr, astra_rcutils_get_error_state()->message);
}
