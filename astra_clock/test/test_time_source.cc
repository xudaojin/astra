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

#include <cstdint>

#include "astra/clock/simulation_clock.hpp"
#include "astra/clock/time_source.hpp"

namespace
{

    using astra::clock::SimulationClock;
    using astra::clock::Time;
    using astra::clock::TimeSource;

    /// Accepts any clock through the base implementation.
    class FakeSource : public TimeSource
    {
    public:
        const char* name() const override { return "fake"; }
    };

    /// Drives the clock it is attached to, like a topic listener would.
    class DrivingSource : public TimeSource
    {
    public:
        bool attach(SimulationClock* target) override
        {
            if (!TimeSource::attach(target))
            {
                return false;
            }
            clock()->set_time(Time::from_nanoseconds(1234));
            return true;
        }
        const char* name() const override { return "driving"; }
    };

    /// Refuses to attach, like a source built for another kind of clock.
    class RejectingSource : public TimeSource
    {
    public:
        bool attach(SimulationClock*) override { return false; }
        const char* name() const override { return "rejecting"; }
    };

} // namespace

TEST(TimeSourceTest, BaseAttachAndDetach)
{
    SimulationClock clock;
    FakeSource source;

    EXPECT_STREQ("fake", source.name());
    EXPECT_TRUE(source.attach(&clock));
    EXPECT_TRUE(source.attach(&clock));
    EXPECT_FALSE(source.attach(nullptr));
    EXPECT_TRUE(source.detach());
    EXPECT_FALSE(source.detach());
}

TEST(TimeSourceTest, SecondClockIsRejectedWhileAttached)
{
    SimulationClock first;
    SimulationClock second;
    FakeSource source;

    EXPECT_TRUE(source.attach(&first));
    EXPECT_FALSE(source.attach(&second));
    EXPECT_FALSE(source.attach(nullptr));
    EXPECT_FALSE(source.attach(&second));

    EXPECT_TRUE(source.detach());
    EXPECT_TRUE(source.attach(&second));
}

TEST(TimeSourceTest, OverrideCanRejectAttach)
{
    SimulationClock clock;
    RejectingSource source;

    EXPECT_FALSE(source.attach(&clock));
    EXPECT_FALSE(source.detach());
}

TEST(TimeSourceTest, SourceCanDriveAttachedClock)
{
    SimulationClock clock;
    DrivingSource source;

    EXPECT_TRUE(source.attach(&clock));
    EXPECT_EQ(1234, clock.now().nanoseconds());
    EXPECT_TRUE(source.detach());

    // Detached: a second attach starts a fresh session and re-publishes the time.
    clock.set_time(Time::from_nanoseconds(0));
    EXPECT_TRUE(source.attach(&clock));
    EXPECT_EQ(1234, clock.now().nanoseconds());
}
