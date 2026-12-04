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

#include <cstddef>
#include <cstring>

#include "astra/rcutils/allocator.hpp"
#include "astra/rcutils/error_handling.hpp"
#include "astra/rcutils/string.hpp"
#include "test/test_util.hpp"

namespace
{

    TEST(AllocatorTest, ZeroInitializedIsInvalid)
    {
        const astra_rcutils_allocator_t allocator = astra_rcutils_get_zero_initialized_allocator();
        EXPECT_EQ(nullptr, allocator.state);
        EXPECT_EQ(nullptr, allocator.allocate);
        EXPECT_EQ(nullptr, allocator.deallocate);
        EXPECT_EQ(nullptr, allocator.reallocate);
        EXPECT_EQ(nullptr, allocator.zero_allocate);
        EXPECT_FALSE(astra_rcutils_allocator_is_valid(&allocator));
        EXPECT_FALSE(astra_rcutils_allocator_is_valid(nullptr));
    }

    TEST(AllocatorTest, DefaultAllocatorRoundtrip)
    {
        const astra_rcutils_allocator_t allocator = astra_rcutils_get_default_allocator();
        ASSERT_TRUE(astra_rcutils_allocator_is_valid(&allocator));

        char* bytes = static_cast<char*>(astra_rcutils_allocate(16, &allocator));
        ASSERT_NE(nullptr, bytes);
        std::memset(bytes, 'a', 16);

        int* zeroed = static_cast<int*>(astra_rcutils_zero_allocate(4, sizeof(int), &allocator));
        ASSERT_NE(nullptr, zeroed);
        for (size_t i = 0; i < 4; ++i)
        {
            EXPECT_EQ(0, zeroed[i]);
        }

        bytes = static_cast<char*>(astra_rcutils_reallocate(bytes, 32, &allocator));
        ASSERT_NE(nullptr, bytes);
        EXPECT_EQ('a', bytes[15]);

        astra_rcutils_deallocate(zeroed, &allocator);
        astra_rcutils_deallocate(bytes, &allocator);
    }

    TEST(AllocatorTest, InlineHelpersTolerateBadInput)
    {
        const astra_rcutils_allocator_t zero = astra_rcutils_get_zero_initialized_allocator();
        EXPECT_EQ(nullptr, astra_rcutils_allocate(8, nullptr));
        EXPECT_EQ(nullptr, astra_rcutils_allocate(8, &zero));
        EXPECT_EQ(nullptr, astra_rcutils_reallocate(nullptr, 8, nullptr));
        EXPECT_EQ(nullptr, astra_rcutils_zero_allocate(1, 8, &zero));
        astra_rcutils_deallocate(nullptr, &zero);
        astra_rcutils_deallocate(nullptr, nullptr);
    }

    TEST(AllocatorTest, CustomAllocatorIsUsed)
    {
        const astra_rcutils_allocator_t original = astra_rcutils_get_default_allocator();
        astra_rcutils_test::CountingAllocatorState state = {0, 0, 0, 0};
        const astra_rcutils_allocator_t custom = astra_rcutils_test::make_counting_allocator(&state);

        ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_set_default_allocator(&custom));
        const astra_rcutils_allocator_t current = astra_rcutils_get_default_allocator();
        EXPECT_EQ(&state, current.state);
        EXPECT_EQ(astra_rcutils_test::counting_allocate, current.allocate);
        const astra_rcutils_allocator_t* handle = astra_rcutils_get_default_allocator_handle();
        ASSERT_NE(nullptr, handle);
        EXPECT_EQ(&state, handle->state);

        char* duplicated = nullptr;
        ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_strdup("abc", &current, &duplicated));
        EXPECT_EQ(1u, state.allocations);
        ASSERT_NE(nullptr, duplicated);
        EXPECT_STREQ("abc", duplicated);
        astra_rcutils_deallocate(duplicated, &current);
        EXPECT_EQ(1u, state.deallocations);

        ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_set_default_allocator(&original));
        EXPECT_EQ(original.state, astra_rcutils_get_default_allocator().state);
    }

    TEST(AllocatorTest, RejectsInvalidAllocator)
    {
        astra_rcutils_initialize_error_handling(ASTRA_RCUTILS_RET_OK);
        EXPECT_EQ(ASTRA_RCUTILS_RET_NULL_ARGUMENT, astra_rcutils_set_default_allocator(nullptr));
        ASSERT_NE(nullptr, astra_rcutils_get_error_state()->message);

        const astra_rcutils_allocator_t zero = astra_rcutils_get_zero_initialized_allocator();
        EXPECT_EQ(ASTRA_RCUTILS_RET_INVALID_ARGUMENT, astra_rcutils_set_default_allocator(&zero));
        ASSERT_NE(nullptr, astra_rcutils_get_error_state()->message);
    }

} // namespace
