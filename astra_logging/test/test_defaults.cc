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

#include "astra/logging/alog.hpp"
#include "astra/logging/kind.hpp"
#include "astra/logging/logger.hpp"
#include "astra/logging/logging.hpp"

// This executable exists to observe the state *before* initialize(): it is the
// only translation unit in the suite that is allowed to assume a pristine
// process-wide logging state.
namespace logging = astra::logging;

TEST(DefaultsTest, UninitializedLoggingUsesConsoleAndTrace)
{
    logging::Logger& logger = logging::get_logger("defaults.before_initialize");
    EXPECT_EQ(logging::Kind::Trace, logger.level());
    EXPECT_TRUE(logger.should_log(logging::Kind::Trace));
    EXPECT_TRUE(logger.should_log(logging::Kind::Info));
    EXPECT_EQ(logging::Kind::Trace, logging::default_level());

    // The default level is the zero value, so nothing is filtered out of the box:
    // ALOGT reaches the console without anyone calling set_default_level().
    const logging::Statistics before = logging::statistics();
    ALOGT << "trace before initialize";
    ALOGI << "console before initialize";
    const logging::Statistics after = logging::statistics();
    EXPECT_EQ(before.written + 2u, after.written);
    EXPECT_EQ(before.dropped, after.dropped);
}

TEST(DefaultsTest, ShutdownWithoutInitializeIsSafe)
{
    logging::shutdown();
    const logging::Statistics before = logging::statistics();
    ALOGW << "warn after shutdown";
    ALOGE << "error after shutdown";
    const logging::Statistics after = logging::statistics();
    EXPECT_EQ(before.written, after.written);
    EXPECT_EQ(before.dropped, after.dropped);
}

TEST(DefaultsTest, InitializeArmsTheDefaultPathAndKeepsTrace)
{
    logging::initialize();
    logging::initialize();
    EXPECT_EQ(logging::Kind::Trace, logging::default_level());
    const logging::Statistics before = logging::statistics();
    ALOGT << "trace after initialize";
    ALOGW << "warn after initialize";
    EXPECT_EQ(before.written + 2u, logging::statistics().written);
}

TEST(DefaultsTest, InitializeKeepsAnExplicitlyConfiguredDefaultLevel)
{
    logging::set_default_level(logging::Kind::Warn);
    logging::initialize();
    EXPECT_EQ(logging::Kind::Warn, logging::default_level());
    const logging::Statistics before = logging::statistics();
    ALOGT << "filtered trace after warn";
    ALOGW << "kept warn";
    EXPECT_EQ(before.written + 1u, logging::statistics().written);
    logging::set_default_level(logging::Kind::Trace);
}
