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

#include <cstdint>
#include <thread>

#if defined(__linux__)
#include <sys/syscall.h>
#endif

#include "astra/rcutils/process.hpp"

TEST(ProcessTest, PidAndTidArePositive)
{
    const int32_t pid = astra_rcutils_get_pid();
    EXPECT_GT(pid, 0);
    EXPECT_EQ(static_cast<int32_t>(::getpid()), pid);

    const int32_t tid = astra_rcutils_get_tid();
    EXPECT_GT(tid, 0);

#if defined(__linux__) && defined(SYS_gettid)
    EXPECT_EQ(static_cast<int32_t>(::syscall(SYS_gettid)), tid);
#endif
}

TEST(ProcessTest, ThreadIdsDiffer)
{
    const int32_t main_tid = astra_rcutils_get_tid();
    int32_t worker_tid = 0;
    std::thread worker([&worker_tid]() { worker_tid = astra_rcutils_get_tid(); });
    worker.join();
    EXPECT_GT(worker_tid, 0);
#if defined(__linux__) && defined(SYS_gettid)
    EXPECT_NE(main_tid, worker_tid);
#endif
}
