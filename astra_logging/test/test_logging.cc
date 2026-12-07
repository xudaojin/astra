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
#include <vector>

#include "astra/logging/logging.hpp"
#include "astra/logging/kind.hpp"
#include "astra/logging/sink.hpp"
#include "test_util.hpp"

namespace logging = astra::logging;
using astra_logging_test::CapturingSink;
using astra_logging_test::make_record;

TEST(LoggingTest, DefaultLevelRoundtrip)
{
    logging::initialize();
    logging::set_default_level(logging::Kind::Info);
    EXPECT_EQ(logging::Kind::Info, logging::default_level());
    logging::set_default_level(logging::Kind::Warn);
    EXPECT_EQ(logging::Kind::Warn, logging::default_level());
}

TEST(LoggingTest, SetSinksReplacesTheListAndKeepsOrder)
{
    auto first = std::make_shared<CapturingSink>();
    auto second = std::make_shared<CapturingSink>();
    logging::initialize();
    logging::set_async(false);
    logging::set_default_level(logging::Kind::Debug);
    logging::set_sinks({first, second});

    logging::Logger& logger = logging::get_logger("logging.sinks");
    logger.set_level(logging::Kind::Debug);
    logger.log(make_record(logging::Kind::Info, "first"));
    logger.log(make_record(logging::Kind::Info, "second"));
    ASSERT_EQ(2u, first->count());
    ASSERT_EQ(2u, second->count());
    EXPECT_EQ("first", first->records()[0].message);
    EXPECT_EQ("second", first->records()[1].message);

    logging::set_sinks({second});
    logger.log(make_record(logging::Kind::Info, "third"));
    EXPECT_EQ(2u, first->count());
    EXPECT_EQ(3u, second->count());
    EXPECT_EQ("third", second->records()[2].message);
    logging::set_default_level(logging::Kind::Warn);
}

TEST(LoggingTest, AddSinkAppendsAndIgnoresNull)
{
    auto capture = std::make_shared<CapturingSink>();
    logging::initialize();
    logging::set_sinks({});
    logging::add_sink(nullptr);
    logging::add_sink(capture);
    logging::Logger& logger = logging::get_logger("logging.add_sink");
    logger.set_level(logging::Kind::Info);
    logger.log(make_record(logging::Kind::Info, "appended"));
    EXPECT_EQ(1u, capture->count());
}

TEST(LoggingTest, StatisticsCountWrittenRecords)
{
    auto capture = std::make_shared<CapturingSink>();
    logging::initialize();
    logging::set_sinks({capture});
    logging::Logger& logger = logging::get_logger("logging.statistics");
    logger.set_level(logging::Kind::Info);

    const logging::Statistics before = logging::statistics();
    logger.log(make_record(logging::Kind::Info, "one"));
    logger.log(make_record(logging::Kind::Info, "two"));
    logger.log(make_record(logging::Kind::Warn, "three"));
    const logging::Statistics after = logging::statistics();
    EXPECT_EQ(3u, after.written - before.written);
    EXPECT_EQ(before.dropped, after.dropped);
    EXPECT_EQ(3u, capture->count());
}

TEST(LoggingTest, FlushCallsEverySink)
{
    auto first = std::make_shared<CapturingSink>();
    auto second = std::make_shared<CapturingSink>();
    logging::initialize();
    logging::set_async(false);
    logging::set_sinks({first, second});
    logging::flush();
    EXPECT_EQ(1, first->flushes());
    EXPECT_EQ(1, second->flushes());
}

TEST(LoggingTest, ShutdownDropsFurtherRecordsAndIsRepeatable)
{
    auto capture = std::make_shared<CapturingSink>();
    logging::initialize();
    logging::set_async(false);
    logging::set_sinks({capture});
    logging::Logger& logger = logging::get_logger("logging.shutdown");
    logger.set_level(logging::Kind::Info);
    logger.log(make_record(logging::Kind::Info, "before shutdown"));
    ASSERT_EQ(1u, capture->count());

    logging::shutdown();
    const logging::Statistics before = logging::statistics();
    for (int index = 0; index < 5; ++index)
    {
        logger.log(make_record(logging::Kind::Error, "after shutdown"));
    }
    EXPECT_EQ(1u, capture->count());
    EXPECT_EQ(before.written, logging::statistics().written);
    EXPECT_EQ(before.dropped, logging::statistics().dropped);

    logging::shutdown();
    logging::initialize();
    auto after_restart = std::make_shared<CapturingSink>();
    logging::add_sink(after_restart);
    logger.log(make_record(logging::Kind::Info, "after restart"));
    EXPECT_EQ(1u, after_restart->count());
}

TEST(LoggingTest, InitializeKeepsConfiguredSinksAndLevels)
{
    auto capture = std::make_shared<CapturingSink>();
    logging::initialize();
    logging::set_sinks({capture});
    logging::set_default_level(logging::Kind::Error);
    logging::initialize();
    EXPECT_EQ(logging::Kind::Error, logging::default_level());

    logging::Logger& logger = logging::get_logger("logging.initialize_idempotent");
    logger.set_level(logging::Kind::Error);
    logger.log(make_record(logging::Kind::Error, "kept"));
    EXPECT_EQ(1u, capture->count());
    logging::set_default_level(logging::Kind::Warn);
}
