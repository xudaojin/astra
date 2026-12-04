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

#include "astra/logging/logger.hpp"
#include "astra/logging/logging.hpp"
#include "astra/logging/sink.hpp"
#include "test_util.hpp"

namespace logging = astra::logging;
using astra_logging_test::CapturingSink;
using astra_logging_test::make_record;

TEST(LoggerTest, GetLoggerReturnsTheSameInstancePerName)
{
    logging::Logger& first = logging::get_logger("logger.same");
    logging::Logger& second = logging::get_logger(std::string("logger.same"));
    EXPECT_EQ(&first, &second);
    EXPECT_STREQ("logger.same", first.name());
    EXPECT_NE(&first, &logging::get_logger("logger.other"));
    EXPECT_STREQ("", logging::get_logger("").name());
}

TEST(LoggerTest, InheritsTheDefaultLevel)
{
    logging::set_default_level(logging::Severity::Warn);
    logging::Logger& logger = logging::get_logger("logger.inherit");
    EXPECT_EQ(logging::Severity::Warn, logger.level());
    EXPECT_FALSE(logger.should_log(logging::Severity::Info));
    EXPECT_TRUE(logger.should_log(logging::Severity::Warn));

    logging::set_default_level(logging::Severity::Debug);
    EXPECT_EQ(logging::Severity::Debug, logger.level());
    EXPECT_TRUE(logger.should_log(logging::Severity::Debug));
    logging::set_default_level(logging::Severity::Warn);
}

TEST(LoggerTest, PerLoggerOverrideWinsOverTheDefault)
{
    logging::set_default_level(logging::Severity::Error);
    logging::Logger& overridden = logging::get_logger("logger.override");
    logging::Logger& inheriting = logging::get_logger("logger.no_override");
    overridden.set_level(logging::Severity::Debug);

    EXPECT_EQ(logging::Severity::Debug, overridden.level());
    EXPECT_TRUE(overridden.should_log(logging::Severity::Debug));
    EXPECT_FALSE(overridden.should_log(logging::Severity::Trace));

    EXPECT_EQ(logging::Severity::Error, inheriting.level());
    EXPECT_FALSE(inheriting.should_log(logging::Severity::Warn));
    EXPECT_TRUE(inheriting.should_log(logging::Severity::Fatal));
    logging::set_default_level(logging::Severity::Warn);
}

TEST(LoggerTest, SetLevelClampsOutOfRangeValues)
{
    logging::Logger& logger = logging::get_logger("logger.clamp");
    logger.set_level(static_cast<logging::Severity>(99));
    EXPECT_EQ(logging::Severity::Fatal, logger.level());
    logger.set_level(static_cast<logging::Severity>(-5));
    EXPECT_EQ(logging::Severity::Trace, logger.level());
    EXPECT_TRUE(logger.should_log(logging::Severity::Trace));
}

TEST(LoggerTest, LogAppliesTheFilterAndDispatches)
{
    auto capture = std::make_shared<CapturingSink>();
    logging::initialize();
    logging::set_sinks({capture});
    logging::set_default_level(logging::Severity::Info);
    logging::Logger& logger = logging::get_logger("logger.log_filter");
    logger.set_level(logging::Severity::Info);

    const logging::Statistics before = logging::statistics();
    logger.log(make_record(logging::Severity::Debug, "suppressed"));
    logger.log(make_record(logging::Severity::Info, "kept"));
    EXPECT_EQ(1u, capture->count());
    EXPECT_EQ("kept", capture->records().front().message);
    EXPECT_EQ(before.written + 1u, logging::statistics().written);
    logging::set_default_level(logging::Severity::Warn);
}
