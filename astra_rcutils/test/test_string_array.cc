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

#include "astra/rcutils/allocator.hpp"
#include "astra/rcutils/error_handling.hpp"
#include "astra/rcutils/string_array.hpp"
#include "test/test_util.hpp"

namespace
{

    TEST(StringArrayTest, InitFiniIdempotent)
    {
        astra_rcutils_string_array_t array = astra_rcutils_get_zero_initialized_string_array();
        EXPECT_EQ(nullptr, array.data);
        EXPECT_EQ(static_cast<size_t>(0), array.size);
        EXPECT_EQ(static_cast<size_t>(0), array.capacity);

        const astra_rcutils_allocator_t allocator = astra_rcutils_get_default_allocator();
        ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_string_array_init(&array, &allocator));
        EXPECT_EQ(ASTRA_RCUTILS_RET_INVALID_STATE, astra_rcutils_string_array_init(&array, &allocator));
        ASSERT_NE(nullptr, astra_rcutils_get_error_state()->message);

        EXPECT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_string_array_fini(&array));
        EXPECT_EQ(nullptr, array.data);
        EXPECT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_string_array_fini(&array));
        EXPECT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_string_array_fini(&array));
        EXPECT_EQ(ASTRA_RCUTILS_RET_NULL_ARGUMENT, astra_rcutils_string_array_fini(nullptr));
    }

    TEST(StringArrayTest, ResizeRejectsUninitializedArray)
    {
        astra_rcutils_string_array_t array = astra_rcutils_get_zero_initialized_string_array();
        astra_rcutils_reset_error_state();
        EXPECT_EQ(ASTRA_RCUTILS_RET_INVALID_STATE, astra_rcutils_string_array_resize(&array, 2));
        EXPECT_NE(nullptr, astra_rcutils_get_error_state()->message);
        EXPECT_EQ(ASTRA_RCUTILS_RET_NULL_ARGUMENT, astra_rcutils_string_array_resize(nullptr, 2));
    }

    TEST(StringArrayTest, AppendAndCompare)
    {
        astra_rcutils_string_array_t array = astra_rcutils_get_zero_initialized_string_array();
        const astra_rcutils_allocator_t allocator = astra_rcutils_get_default_allocator();
        ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_string_array_init(&array, &allocator));

        ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_string_array_append(&array, "alpha"));
        ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_string_array_append(&array, "beta"));
        ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_string_array_append(&array, "gamma"));
        ASSERT_EQ(static_cast<size_t>(3), array.size);
        EXPECT_STREQ("alpha", array.data[0]);
        EXPECT_STREQ("beta", array.data[1]);
        EXPECT_STREQ("gamma", array.data[2]);

        astra_rcutils_string_array_t other = astra_rcutils_get_zero_initialized_string_array();
        ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_string_array_init(&other, &allocator));
        ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_string_array_append(&other, "alpha"));
        ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_string_array_append(&other, "beta"));
        ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_string_array_append(&other, "gamma"));
        EXPECT_TRUE(astra_rcutils_string_array_eq(&array, &other));

        EXPECT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_string_array_resize(&other, 2));
        EXPECT_FALSE(astra_rcutils_string_array_eq(&array, &other));

        astra_rcutils_string_array_t empty = astra_rcutils_get_zero_initialized_string_array();
        astra_rcutils_string_array_t empty_other = astra_rcutils_get_zero_initialized_string_array();
        EXPECT_TRUE(astra_rcutils_string_array_eq(&empty, &empty_other));
        EXPECT_FALSE(astra_rcutils_string_array_eq(&array, nullptr));
        EXPECT_FALSE(astra_rcutils_string_array_eq(nullptr, nullptr));

        EXPECT_EQ(ASTRA_RCUTILS_RET_NULL_ARGUMENT, astra_rcutils_string_array_append(&array, nullptr));
        EXPECT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_string_array_fini(&array));
        EXPECT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_string_array_fini(&other));
    }

    TEST(StringArrayTest, ShrinkReleasesElements)
    {
        astra_rcutils_test::CountingAllocatorState state = {0, 0, 0, 0};
        const astra_rcutils_allocator_t counting = astra_rcutils_test::make_counting_allocator(&state);

        astra_rcutils_string_array_t array = astra_rcutils_get_zero_initialized_string_array();
        ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_string_array_init(&array, &counting));
        ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_string_array_append(&array, "one"));
        ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_string_array_append(&array, "two"));
        ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_string_array_append(&array, "three"));
        EXPECT_EQ(static_cast<size_t>(3), state.allocations);
        EXPECT_EQ(static_cast<size_t>(0), state.deallocations);
        ASSERT_EQ(static_cast<size_t>(3), array.size);

        ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_string_array_resize(&array, 1));
        EXPECT_EQ(static_cast<size_t>(1), array.size);
        EXPECT_EQ(static_cast<size_t>(2), state.deallocations);
        EXPECT_EQ(nullptr, array.data[1]);
        EXPECT_EQ(nullptr, array.data[2]);
        EXPECT_STREQ("one", array.data[0]);

        ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_string_array_fini(&array));
        EXPECT_EQ(static_cast<size_t>(4), state.deallocations);
        EXPECT_EQ(nullptr, array.data);
    }

    TEST(StringArrayTest, GrowKeepsElementsAndNullsNewSlots)
    {
        const astra_rcutils_allocator_t allocator = astra_rcutils_get_default_allocator();
        astra_rcutils_string_array_t array = astra_rcutils_get_zero_initialized_string_array();
        ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_string_array_init(&array, &allocator));
        ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_string_array_append(&array, "first"));

        ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_string_array_resize(&array, 5));
        ASSERT_EQ(static_cast<size_t>(5), array.size);
        EXPECT_STREQ("first", array.data[0]);
        for (size_t i = 1; i < array.size; ++i)
        {
            EXPECT_EQ(nullptr, array.data[i]);
        }

        ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_string_array_append(&array, "sixth"));
        EXPECT_STREQ("sixth", array.data[5]);
        EXPECT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_string_array_fini(&array));
    }

    TEST(StringArrayTest, AppendAllocationFailureKeepsArrayUsable)
    {
        const astra_rcutils_allocator_t failing = astra_rcutils_test::make_failing_allocator();
        astra_rcutils_string_array_t array = astra_rcutils_get_zero_initialized_string_array();
        ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_string_array_init(&array, &failing));
        astra_rcutils_reset_error_state();
        EXPECT_EQ(ASTRA_RCUTILS_RET_BAD_ALLOC, astra_rcutils_string_array_append(&array, "x"));
        EXPECT_EQ(static_cast<size_t>(0), array.size);
        EXPECT_EQ(nullptr, array.data);
        EXPECT_NE(nullptr, astra_rcutils_get_error_state()->message);
        EXPECT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_string_array_fini(&array));
    }

} // namespace
