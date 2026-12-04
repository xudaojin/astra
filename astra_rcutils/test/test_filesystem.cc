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

#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "astra/rcutils/allocator.hpp"
#include "astra/rcutils/error_handling.hpp"
#include "astra/rcutils/filesystem.hpp"
#include "test/test_util.hpp"

namespace
{

    const astra_rcutils_allocator_t& default_allocator()
    {
        static const astra_rcutils_allocator_t allocator = astra_rcutils_get_default_allocator();
        return allocator;
    }

    struct TempDirectory
    {
        char path[64];
        bool valid;

        TempDirectory() : path("/tmp/astra_rcutils_fs_XXXXXX"), valid(false) { valid = ::mkdtemp(path) != nullptr; }

        ~TempDirectory()
        {
            if (valid)
            {
                ::rmdir(path);
            }
        }
    };

} // namespace

TEST(FilesystemTest, ExistsDirectoryAndFile)
{
    TempDirectory directory;
    ASSERT_TRUE(directory.valid);

    bool exists = false;
    bool is_directory = false;
    bool is_file = false;
    ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_exists(directory.path, &exists));
    EXPECT_TRUE(exists);
    ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_is_directory(directory.path, &is_directory));
    EXPECT_TRUE(is_directory);
    ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_is_file(directory.path, &is_file));
    EXPECT_FALSE(is_file);

    const std::string file_path = std::string(directory.path) + "/sample.txt";
    std::FILE* file = std::fopen(file_path.c_str(), "w");
    ASSERT_NE(nullptr, file);
    std::fputs("astra", file);
    std::fclose(file);

    ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_exists(file_path.c_str(), &exists));
    EXPECT_TRUE(exists);
    ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_is_file(file_path.c_str(), &is_file));
    EXPECT_TRUE(is_file);
    ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_is_directory(file_path.c_str(), &is_directory));
    EXPECT_FALSE(is_directory);

    const std::string missing_path = std::string(directory.path) + "/no_such_file";
    ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_exists(missing_path.c_str(), &exists));
    EXPECT_FALSE(exists);
    ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_is_file(missing_path.c_str(), &is_file));
    EXPECT_FALSE(is_file);
    ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_is_directory(missing_path.c_str(), &is_directory));
    EXPECT_FALSE(is_directory);

    std::remove(file_path.c_str());
}

TEST(FilesystemTest, JoinPathBoundaries)
{
    struct Case
    {
        const char* left;
        const char* right;
        const char* expected;
    };
    const Case cases[] = {
        {"", "", ""},       {"", "x", "x"},     {"a", "", "a"},         {"a", "b", "a/b"},
        {"a/", "b", "a/b"}, {"a", "/b", "a/b"}, {"/", "x", "/x"},       {"a/", "/b", "a/b"},
        {"a", "/", "a/"},   {"/", "/", "/"},    {"a//", "//b", "a//b"},
    };
    for (const Case& test_case : cases)
    {
        char* joined = nullptr;
        ASSERT_EQ(ASTRA_RCUTILS_RET_OK,
                  astra_rcutils_join_path(test_case.left, test_case.right, &default_allocator(), &joined))
            << test_case.left << " + " << test_case.right;
        ASSERT_NE(nullptr, joined);
        EXPECT_STREQ(test_case.expected, joined);
        astra_rcutils_deallocate(joined, &default_allocator());
    }
}

TEST(FilesystemTest, JoinPathAllocationFailure)
{
    const astra_rcutils_allocator_t failing = astra_rcutils_test::make_failing_allocator();
    char* joined = reinterpret_cast<char*>(0x1);
    astra_rcutils_reset_error_state();
    EXPECT_EQ(ASTRA_RCUTILS_RET_BAD_ALLOC, astra_rcutils_join_path("left", "right", &failing, &joined));
    EXPECT_EQ(nullptr, joined);
    EXPECT_NE(nullptr, astra_rcutils_get_error_state()->message);
}

TEST(FilesystemTest, InvalidArguments)
{
    bool flag = false;
    astra_rcutils_reset_error_state();
    EXPECT_EQ(ASTRA_RCUTILS_RET_NULL_ARGUMENT, astra_rcutils_exists(nullptr, &flag));
    EXPECT_EQ(ASTRA_RCUTILS_RET_NULL_ARGUMENT, astra_rcutils_exists("/tmp", nullptr));
    EXPECT_EQ(ASTRA_RCUTILS_RET_INVALID_ARGUMENT, astra_rcutils_exists("", &flag));
    EXPECT_EQ(ASTRA_RCUTILS_RET_NULL_ARGUMENT, astra_rcutils_is_directory(nullptr, &flag));
    EXPECT_EQ(ASTRA_RCUTILS_RET_INVALID_ARGUMENT, astra_rcutils_is_file("", &flag));
    EXPECT_NE(nullptr, astra_rcutils_get_error_state()->message);

    char* joined = nullptr;
    EXPECT_EQ(ASTRA_RCUTILS_RET_NULL_ARGUMENT, astra_rcutils_join_path(nullptr, "b", &default_allocator(), &joined));
    EXPECT_EQ(ASTRA_RCUTILS_RET_NULL_ARGUMENT, astra_rcutils_join_path("a", nullptr, &default_allocator(), &joined));
    EXPECT_EQ(ASTRA_RCUTILS_RET_NULL_ARGUMENT, astra_rcutils_join_path("a", "b", nullptr, &joined));
    EXPECT_EQ(ASTRA_RCUTILS_RET_NULL_ARGUMENT, astra_rcutils_join_path("a", "b", &default_allocator(), nullptr));
    const astra_rcutils_allocator_t zero = astra_rcutils_get_zero_initialized_allocator();
    EXPECT_EQ(ASTRA_RCUTILS_RET_INVALID_ARGUMENT, astra_rcutils_join_path("a", "b", &zero, &joined));
}
