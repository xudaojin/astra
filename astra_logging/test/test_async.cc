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

#include <memory>
#include <string>

#include "astra/logging/logging.hpp"
#include "astra/logging/severity.hpp"
#include "astra/logging/sink.hpp"
#include "test_util.hpp"

namespace logging = astra::logging;
using astra_logging_test::BlockingTraceSink;
using astra_logging_test::CapturingSink;
using astra_logging_test::make_record;

TEST(AsyncTest, PreservesOrderAndFlushes)
{
    auto capture = std::make_shared<CapturingSink>();
    logging::initialize();
    logging::set_default_level(logging::Severity::Debug);
    logging::set_sinks({capture});
    logging::Logger& logger = logging::get_logger("async.order");
    logger.set_level(logging::Severity::Debug);
    logging::set_async(true, 1024);

    for (int index = 0; index < 200; ++index)
    {
        logger.log(make_record(logging::Severity::Info, "msg " + std::to_string(index)));
    }
    logging::flush();
    const std::vector<logging::LogRecord> records = capture->records();
    ASSERT_EQ(200u, records.size());
    for (int index = 0; index < 200; ++index)
    {
        ASSERT_EQ("msg " + std::to_string(index), records[static_cast<size_t>(index)].message);
    }
    EXPECT_EQ(1, capture->flushes());
    logging::set_async(false);
    logging::set_default_level(logging::Severity::Warn);
}

TEST(AsyncTest, FullQueueDropsBelowWarnAndCountsIt)
{
    auto blocking = std::make_shared<BlockingTraceSink>();
    logging::initialize();
    logging::set_default_level(logging::Severity::Trace);
    logging::set_sinks({blocking});
    logging::Logger& logger = logging::get_logger("async.full_queue");
    logger.set_level(logging::Severity::Trace);
    logging::set_async(true, 2);

    const logging::Statistics before = logging::statistics();
    logger.log(make_record(logging::Severity::Trace, "blocking"));
    ASSERT_TRUE(blocking->wait_until_blocked());

    for (int index = 0; index < 100; ++index)
    {
        logger.log(make_record(logging::Severity::Trace, "dropped " + std::to_string(index)));
    }
    const logging::Statistics during = logging::statistics();
    EXPECT_EQ(before.written, during.written);
    EXPECT_EQ(before.dropped + 98u, during.dropped);

    blocking->release();
    logging::flush();
    const logging::Statistics after = logging::statistics();
    EXPECT_EQ(before.written + 3u, after.written);
    EXPECT_EQ(after.written - before.written + after.dropped - before.dropped, 101u);
    EXPECT_EQ(3u, blocking->blocked_trace_count());

    logging::set_async(false);
    logging::set_default_level(logging::Severity::Warn);
}

TEST(AsyncTest, WarnAndAboveNeverDropAndFallBackToSynchronousWrite)
{
    auto blocking = std::make_shared<BlockingTraceSink>();
    logging::initialize();
    logging::set_default_level(logging::Severity::Trace);
    logging::set_sinks({blocking});
    logging::Logger& logger = logging::get_logger("async.warn_fallback");
    logger.set_level(logging::Severity::Trace);
    logging::set_async(true, 1);

    const logging::Statistics before = logging::statistics();
    logger.log(make_record(logging::Severity::Trace, "blocking"));
    ASSERT_TRUE(blocking->wait_until_blocked());
    logger.log(make_record(logging::Severity::Trace, "queued"));

    for (int index = 0; index < 50; ++index)
    {
        logger.log(make_record(logging::Severity::Warn, "warn " + std::to_string(index)));
    }
    const std::vector<std::string> warnings = blocking->warn_messages();
    EXPECT_EQ(50u, warnings.size());
    EXPECT_EQ("warn 0", warnings.front());
    EXPECT_EQ("warn 49", warnings.back());
    EXPECT_EQ(before.dropped, logging::statistics().dropped);

    blocking->release();
    logging::flush();
    const logging::Statistics after = logging::statistics();
    EXPECT_EQ(before.written + 52u, after.written);
    EXPECT_EQ(after.written - before.written + after.dropped - before.dropped, 52u);

    logging::set_async(false);
    logging::set_default_level(logging::Severity::Warn);
}

TEST(AsyncTest, DisablingAsyncReturnsToSynchronousDispatch)
{
    auto capture = std::make_shared<CapturingSink>();
    logging::initialize();
    logging::set_default_level(logging::Severity::Info);
    logging::set_sinks({capture});
    logging::Logger& logger = logging::get_logger("async.toggle");
    logger.set_level(logging::Severity::Info);

    logging::set_async(true, 64);
    logger.log(make_record(logging::Severity::Info, "async"));
    logging::set_async(false);
    EXPECT_EQ(1u, capture->count());

    logger.log(make_record(logging::Severity::Info, "sync"));
    EXPECT_EQ(2u, capture->count());
    EXPECT_EQ("sync", capture->records()[1].message);
    logging::set_default_level(logging::Severity::Warn);
}

TEST(AsyncTest, SetAsyncTwiceRebuildsTheQueue)
{
    auto capture = std::make_shared<CapturingSink>();
    logging::initialize();
    logging::set_default_level(logging::Severity::Info);
    logging::set_sinks({capture});
    logging::Logger& logger = logging::get_logger("async.rebuild");
    logger.set_level(logging::Severity::Info);

    logging::set_async(true, 8);
    logger.log(make_record(logging::Severity::Info, "before rebuild"));
    logging::set_async(true, 4);
    logger.log(make_record(logging::Severity::Info, "after rebuild"));
    logging::flush();
    ASSERT_EQ(2u, capture->count());
    EXPECT_EQ("before rebuild", capture->records()[0].message);
    EXPECT_EQ("after rebuild", capture->records()[1].message);
    logging::set_async(false);
    logging::set_default_level(logging::Severity::Warn);
}
