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

#include <cerrno>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

#include <stdlib.h>
#include <unistd.h>

#include "astra/rcpputils/filesystem.hpp"
#include "astra/rcpputils/scope_guard.hpp"
#include "astra/rcutils/allocator.hpp"
#include "astra/rcutils/types.hpp"

namespace rcpputils = astra::rcpputils;

namespace
{

    void* failing_allocate(void* /*state*/, size_t /*size*/) { return nullptr; }

    void failing_deallocate(void* /*state*/, void* /*pointer*/) {}

    void* failing_reallocate(void* /*state*/, void* /*pointer*/, size_t /*size*/) { return nullptr; }

    void* failing_zero_allocate(void* /*state*/, size_t /*elements*/, size_t /*size*/) { return nullptr; }

    /// A structurally valid allocator whose every allocation fails.
    astra_rcutils_allocator_t make_failing_allocator()
    {
        astra_rcutils_allocator_t allocator = {nullptr, failing_allocate, failing_deallocate, failing_reallocate,
                                               failing_zero_allocate};
        return allocator;
    }

    class FilesystemTest : public ::testing::Test
    {
    protected:
        void SetUp() override
        {
            std::string pattern = ::testing::TempDir() + "/astra_rcpputils_fs_XXXXXX";
            std::vector<char> buffer(pattern.begin(), pattern.end());
            buffer.push_back('\0');
            const char* created = ::mkdtemp(buffer.data());
            ASSERT_NE(nullptr, created);
            directory_ = created;
        }

        void TearDown() override
        {
            if (!directory_.empty())
            {
                (void)::rmdir(directory_.c_str());
            }
        }

        std::string directory_;
    };

} // namespace

TEST(PathJoinTest, ReusesRcutilsSemantics)
{
    EXPECT_EQ("a/b", rcpputils::path_join("a", "b"));
    EXPECT_EQ("a/b", rcpputils::path_join("a/", "b"));
    EXPECT_EQ("a/b", rcpputils::path_join("a", "/b"));
    EXPECT_EQ("a/b", rcpputils::path_join("a/", "/b"));
    EXPECT_EQ("b", rcpputils::path_join("", "b"));
    EXPECT_EQ("a", rcpputils::path_join("a", ""));
    EXPECT_EQ("", rcpputils::path_join("", ""));
}

TEST_F(FilesystemTest, ClassifiesPaths)
{
    const std::string file = rcpputils::path_join(directory_, "note.txt");
    const std::string missing = rcpputils::path_join(directory_, "missing.txt");
    rcpputils::write_text_file(file, "hello");

    EXPECT_TRUE(rcpputils::path_exists(directory_));
    EXPECT_TRUE(rcpputils::path_exists(file));
    EXPECT_FALSE(rcpputils::path_exists(missing));

    EXPECT_TRUE(rcpputils::is_directory(directory_));
    EXPECT_FALSE(rcpputils::is_directory(file));
    EXPECT_FALSE(rcpputils::is_directory(missing));

    EXPECT_TRUE(rcpputils::is_file(file));
    EXPECT_FALSE(rcpputils::is_file(directory_));
    EXPECT_FALSE(rcpputils::is_file(missing));
}

TEST_F(FilesystemTest, WriteThenReadRoundTrip)
{
    const std::string path = rcpputils::path_join(directory_, "round_trip.txt");

    std::string content = "line one\nline two";
    content.push_back('\0');
    content += "tail";
    rcpputils::write_text_file(path, content);

    std::string read_back;
    rcpputils::read_text_file(path, &read_back);
    EXPECT_EQ(content, read_back);
    EXPECT_EQ(content.size(), read_back.size());

    // An existing file is truncated, not appended to.
    rcpputils::write_text_file(path, "");
    rcpputils::read_text_file(path, &read_back);
    EXPECT_EQ("", read_back);
}

TEST_F(FilesystemTest, ReadMissingFileThrowsWithErrnoText)
{
    const std::string path = rcpputils::path_join(directory_, "absent.txt");
    try
    {
        std::string content;
        rcpputils::read_text_file(path, &content);
        FAIL() << "read_text_file must throw for a missing file";
    }
    catch (const std::runtime_error& error)
    {
        const std::string message = error.what();
        EXPECT_NE(std::string::npos, message.find("read_text_file")) << message;
        EXPECT_NE(std::string::npos, message.find(path)) << message;
        EXPECT_NE(std::string::npos, message.find(std::strerror(ENOENT))) << message;
        EXPECT_NE(std::string::npos, message.find("errno=")) << message;
    }
}

TEST_F(FilesystemTest, FailedReadClearsTheOutput)
{
    std::string content = "stale";
    EXPECT_THROW(rcpputils::read_text_file(rcpputils::path_join(directory_, "absent.txt"), &content),
                 std::runtime_error);
    EXPECT_EQ("", content);
}

TEST_F(FilesystemTest, WriteToMissingDirectoryThrowsWithErrnoText)
{
    const std::string path = rcpputils::path_join(rcpputils::path_join(directory_, "absent_directory"), "file.txt");
    try
    {
        rcpputils::write_text_file(path, "content");
        FAIL() << "write_text_file must throw when the parent directory is missing";
    }
    catch (const std::runtime_error& error)
    {
        const std::string message = error.what();
        EXPECT_NE(std::string::npos, message.find("write_text_file")) << message;
        EXPECT_NE(std::string::npos, message.find(path)) << message;
        EXPECT_NE(std::string::npos, message.find(std::strerror(ENOENT))) << message;
    }
}

TEST(PathJoinTest, AllocationFailureThrows)
{
    const astra_rcutils_allocator_t original = astra_rcutils_get_default_allocator();
    auto restore = rcpputils::make_scope_guard([&original]() { (void)astra_rcutils_set_default_allocator(&original); });

    const astra_rcutils_allocator_t failing = make_failing_allocator();
    ASSERT_EQ(ASTRA_RCUTILS_RET_OK, astra_rcutils_set_default_allocator(&failing));

    try
    {
        (void)rcpputils::path_join("left", "right");
        FAIL() << "path_join must throw when the default allocator fails";
    }
    catch (const std::runtime_error& error)
    {
        const std::string message = error.what();
        EXPECT_EQ(0u, message.rfind("ASTRA_RCUTILS_RET_BAD_ALLOC: ", 0)) << message;
        EXPECT_NE(std::string::npos, message.find("astra_rcutils_join_path")) << message;
    }
    (void)restore;
}

TEST(ReadTextFileTest, RejectsNullOutput)
{
    EXPECT_THROW(rcpputils::read_text_file("ignored", nullptr), std::runtime_error);
}
