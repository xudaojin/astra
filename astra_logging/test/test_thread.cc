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

#include <algorithm>
#include <atomic>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "astra/logging/alog.hpp"
#include "astra/logging/logging.hpp"
#include "astra/logging/severity.hpp"
#include "test_util.hpp"

namespace logging = astra::logging;
using astra_logging_test::CapturingSink;
using astra_logging_test::make_record;

namespace
{

    constexpr int kThreadCount = 8;
    constexpr int kRecordsPerThread = 2000;
    constexpr uint64_t kTotalRecords = static_cast<uint64_t>(kThreadCount) * static_cast<uint64_t>(kRecordsPerThread);

    struct StatisticsDelta
    {
        uint64_t written;
        uint64_t dropped;
    };

    StatisticsDelta delta_since(const logging::Statistics& before)
    {
        const logging::Statistics after = logging::statistics();
        return StatisticsDelta{after.written - before.written, after.dropped - before.dropped};
    }

} // namespace

TEST(ThreadTest, ConcurrentSynchronousLoggingIsConserved)
{
    auto capture = std::make_shared<CapturingSink>();
    logging::initialize();
    logging::set_async(false);
    logging::set_default_level(logging::Severity::Warn);
    logging::set_sinks({capture});
    const logging::Statistics before = logging::statistics();

    std::vector<std::thread> threads;
    threads.reserve(kThreadCount);
    for (int thread_index = 0; thread_index < kThreadCount; ++thread_index)
    {
        threads.emplace_back(
            [thread_index]
            {
                logging::Logger& logger = logging::get_logger("thread.sync." + std::to_string(thread_index));
                logger.set_level(logging::Severity::Warn);
                for (int record_index = 0; record_index < kRecordsPerThread; ++record_index)
                {
                    logger.log(make_record(logging::Severity::Warn, "concurrent"));
                }
            });
    }
    for (std::thread& thread : threads)
    {
        thread.join();
    }

    const StatisticsDelta delta = delta_since(before);
    EXPECT_EQ(kTotalRecords, delta.written);
    EXPECT_EQ(0u, delta.dropped);
    EXPECT_EQ(static_cast<size_t>(kTotalRecords), capture->count());
}

TEST(ThreadTest, ConcurrentAsyncLoggingKeepsWrittenPlusDropped)
{
    auto capture = std::make_shared<CapturingSink>();
    logging::initialize();
    logging::set_default_level(logging::Severity::Trace);
    logging::get_logger(logging::kDefaultLoggerName).set_level(logging::Severity::Trace);
    logging::set_sinks({capture});
    logging::set_async(true, 256);
    const logging::Statistics before = logging::statistics();

    std::vector<std::thread> threads;
    threads.reserve(kThreadCount);
    for (int thread_index = 0; thread_index < kThreadCount; ++thread_index)
    {
        threads.emplace_back(
            []
            {
                for (int record_index = 0; record_index < kRecordsPerThread; ++record_index)
                {
                    ALOGT << "concurrent async " << record_index;
                }
            });
    }
    for (std::thread& thread : threads)
    {
        thread.join();
    }
    logging::flush();

    const StatisticsDelta delta = delta_since(before);
    EXPECT_EQ(kTotalRecords, delta.written + delta.dropped);
    EXPECT_EQ(static_cast<size_t>(delta.written), capture->count());

    logging::set_async(false);
    logging::set_default_level(logging::Severity::Warn);
}

TEST(ThreadTest, ConcurrentMacrosAndNamedMacrosDoNotInterleaveMessages)
{
    auto capture = std::make_shared<CapturingSink>();
    logging::initialize();
    logging::set_async(false);
    logging::set_default_level(logging::Severity::Info);
    logging::get_logger(logging::kDefaultLoggerName).set_level(logging::Severity::Info);
    logging::set_sinks({capture});

    std::vector<std::thread> threads;
    threads.reserve(kThreadCount);
    for (int thread_index = 0; thread_index < kThreadCount; ++thread_index)
    {
        threads.emplace_back(
            [thread_index]
            {
                for (int record_index = 0; record_index < 200; ++record_index)
                {
                    ALOGI << "t" << thread_index << " r" << record_index;
                }
            });
    }
    for (std::thread& thread : threads)
    {
        thread.join();
    }

    const std::vector<logging::LogRecord> records = capture->records();
    ASSERT_EQ(static_cast<size_t>(kThreadCount * 200), records.size());
    for (const logging::LogRecord& record : records)
    {
        EXPECT_EQ('t', record.message.front());
        EXPECT_EQ(1, std::count(record.message.begin(), record.message.end(), ' '));
        EXPECT_NE(std::string::npos, record.message.find(" r"));
    }
    logging::set_default_level(logging::Severity::Warn);
}
