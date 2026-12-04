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
#include <thread>

#include "astra/rcpputils/thread_name.hpp"

namespace rcpputils = astra::rcpputils;

TEST(ThreadNameTest, SetAndGetRoundTrip)
{
    rcpputils::set_thread_name("astra-worker");
    EXPECT_EQ("astra-worker", rcpputils::get_thread_name());
}

TEST(ThreadNameTest, FifteenByteNameIsPreserved)
{
    const std::string name(15, 'n');
    rcpputils::set_thread_name(name);
    EXPECT_EQ(name, rcpputils::get_thread_name());
}

TEST(ThreadNameTest, LongNameIsTruncatedToFifteenBytes)
{
    const std::string long_name = "0123456789abcdefghij";
    ASSERT_GT(long_name.size(), static_cast<std::string::size_type>(15));
    rcpputils::set_thread_name(long_name);

    const std::string actual = rcpputils::get_thread_name();
    EXPECT_EQ(static_cast<std::string::size_type>(15), actual.size());
    EXPECT_EQ(long_name.substr(0, 15), actual);
    EXPECT_EQ('e', actual.back());
}

TEST(ThreadNameTest, EmptyNameIsRejected) { EXPECT_THROW(rcpputils::set_thread_name(""), std::invalid_argument); }

TEST(ThreadNameTest, NameIsPerThread)
{
    rcpputils::set_thread_name("main-thread");
    std::string worker_name;
    std::thread worker(
        [&worker_name]()
        {
            rcpputils::set_thread_name("worker");
            worker_name = rcpputils::get_thread_name();
        });
    worker.join();

    EXPECT_EQ("worker", worker_name);
    EXPECT_EQ("main-thread", rcpputils::get_thread_name());
}
