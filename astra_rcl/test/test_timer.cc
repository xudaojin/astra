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

#include "astra/rcl/errors.hpp"
#include "astra/rcl/timer.hpp"

#include "rcl_test_support.hpp"

namespace
{

    /// A hand driven clock: the whole timer contract becomes deterministic, which is
    /// what makes "ready after exactly one period" a testable statement.
    std::int64_t g_now_ns = 0;

    std::int64_t FakeNow(void* user_data)
    {
        static_cast<void>(user_data);
        return g_now_ns;
    }

    struct CallbackRecorder
    {
        int calls{0};
        std::int64_t last_now{0};
    };

    void RecordCall(void* user_data)
    {
        auto* recorder = static_cast<CallbackRecorder*>(user_data);
        ++recorder->calls;
        recorder->last_now = g_now_ns;
    }

    astra_rcl_clock_t FakeClock()
    {
        astra_rcl_clock_t clock;
        clock.now_ns = &FakeNow;
        clock.user_data = nullptr;
        return clock;
    }

    class TimerTest : public ::testing::Test
    {
    protected:
        void SetUp() override { g_now_ns = 0; }
        void TearDown() override
        {
            static_cast<void>(astra_rcl_timer_fini(&timer_));
            g_now_ns = 0;
        }

        void Init(std::int64_t period_ns)
        {
            const astra_rcl_clock_t clock = FakeClock();
            ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_timer_init(&timer_, &clock, period_ns, &RecordCall, &recorder_))
                << astra_rcl_test::LastError();
        }

        astra_rcl_timer_t timer_{};
        CallbackRecorder recorder_{};
    };

} // namespace

TEST_F(TimerTest, InitRejectsBadArguments)
{
    const astra_rcl_clock_t clock = FakeClock();
    astra_rcl_timer_t timer{};

    EXPECT_EQ(ASTRA_RCL_RET_INVALID_ARGUMENT, astra_rcl_timer_init(nullptr, &clock, 100, &RecordCall, &recorder_));
    EXPECT_EQ(ASTRA_RCL_RET_INVALID_ARGUMENT, astra_rcl_timer_init(&timer, &clock, 100, nullptr, &recorder_));
    EXPECT_NE(std::string::npos, astra_rcl_test::LastError().find("callback"));
    EXPECT_EQ(ASTRA_RCL_RET_INVALID_ARGUMENT, astra_rcl_timer_init(&timer, &clock, 0, &RecordCall, &recorder_));
    EXPECT_EQ(ASTRA_RCL_RET_INVALID_ARGUMENT, astra_rcl_timer_init(&timer, &clock, -5, &RecordCall, &recorder_));
    astra_rcl_clock_t broken_clock{};
    EXPECT_EQ(ASTRA_RCL_RET_INVALID_ARGUMENT,
              astra_rcl_timer_init(&timer, &broken_clock, 100, &RecordCall, &recorder_));
    // Every rejected call left the handle untouched, so it is still usable.
    EXPECT_EQ(nullptr, timer.impl);
}

TEST_F(TimerTest, IsReadyFollowsTheDeadline)
{
    Init(1000);
    EXPECT_FALSE(astra_rcl_timer_is_ready(&timer_));

    g_now_ns = 999;
    EXPECT_FALSE(astra_rcl_timer_is_ready(&timer_));

    g_now_ns = 1000;
    EXPECT_TRUE(astra_rcl_timer_is_ready(&timer_));
}

TEST_F(TimerTest, CallFiresOnceAndRearms)
{
    Init(1000);
    g_now_ns = 1000;
    ASSERT_TRUE(astra_rcl_timer_is_ready(&timer_));

    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_timer_call(&timer_)) << astra_rcl_test::LastError();
    EXPECT_EQ(1, recorder_.calls);
    EXPECT_EQ(1000, recorder_.last_now);
    EXPECT_FALSE(astra_rcl_timer_is_ready(&timer_)) << "call() must rearm the next deadline";

    g_now_ns = 1999;
    EXPECT_FALSE(astra_rcl_timer_is_ready(&timer_));
    g_now_ns = 2000;
    EXPECT_TRUE(astra_rcl_timer_is_ready(&timer_));

    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_timer_call(&timer_));
    EXPECT_EQ(2, recorder_.calls);
}

TEST_F(TimerTest, EarlyCallIsANoOp)
{
    Init(1000);
    g_now_ns = 500;
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_timer_call(&timer_));
    EXPECT_EQ(0, recorder_.calls) << "an early call must not invoke the callback";

    g_now_ns = 999;
    EXPECT_FALSE(astra_rcl_timer_is_ready(&timer_)) << "an early call must not move the deadline either";
    g_now_ns = 1000;
    EXPECT_TRUE(astra_rcl_timer_is_ready(&timer_));
}

TEST_F(TimerTest, ResetRearmsFromNow)
{
    Init(1000);
    g_now_ns = 1000;
    ASSERT_TRUE(astra_rcl_timer_is_ready(&timer_));

    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_timer_reset(&timer_)) << astra_rcl_test::LastError();
    EXPECT_FALSE(astra_rcl_timer_is_ready(&timer_)) << "reset() must drop the ready state";

    g_now_ns = 1999;
    EXPECT_FALSE(astra_rcl_timer_is_ready(&timer_));
    g_now_ns = 2000;
    EXPECT_TRUE(astra_rcl_timer_is_ready(&timer_));
    EXPECT_EQ(0, recorder_.calls) << "reset() must not invoke the callback";
}

TEST_F(TimerTest, TimeUntilNext)
{
    Init(1000);
    EXPECT_EQ(1000, astra_rcl_timer_time_until_next(&timer_));
    g_now_ns = 400;
    EXPECT_EQ(600, astra_rcl_timer_time_until_next(&timer_));
    g_now_ns = 5000;
    EXPECT_EQ(0, astra_rcl_timer_time_until_next(&timer_)) << "a passed deadline reports 0";
}

TEST_F(TimerTest, DefaultClockIsArmedAndMonotonic)
{
    astra_rcl_timer_t timer{};
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_timer_init(&timer, nullptr, 1000000000LL, &RecordCall, &recorder_))
        << astra_rcl_test::LastError();
    EXPECT_FALSE(astra_rcl_timer_is_ready(&timer_));
    const int64_t remaining = astra_rcl_timer_time_until_next(&timer);
    EXPECT_GT(remaining, 0);
    EXPECT_LE(remaining, 1000000000LL);
    EXPECT_EQ(ASTRA_RCL_RET_OK, astra_rcl_timer_fini(&timer));
}

TEST_F(TimerTest, DoubleInitAndIdempotentFini)
{
    astra_rcl_timer_t timer{};
    const astra_rcl_clock_t clock = FakeClock();
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_timer_init(&timer, &clock, 1000, &RecordCall, &recorder_));
    EXPECT_EQ(ASTRA_RCL_RET_ALREADY_INITIALIZED, astra_rcl_timer_init(&timer, &clock, 1000, &RecordCall, &recorder_));

    EXPECT_EQ(ASTRA_RCL_RET_OK, astra_rcl_timer_fini(&timer));
    EXPECT_EQ(ASTRA_RCL_RET_OK, astra_rcl_timer_fini(&timer)) << "fini must be idempotent";
    EXPECT_FALSE(astra_rcl_timer_is_ready(&timer));
    EXPECT_EQ(-1, astra_rcl_timer_time_until_next(&timer));
    EXPECT_EQ(ASTRA_RCL_RET_NOT_INITIALIZED, astra_rcl_timer_call(&timer));
    EXPECT_EQ(ASTRA_RCL_RET_NOT_INITIALIZED, astra_rcl_timer_reset(&timer));
    EXPECT_EQ(ASTRA_RCL_RET_INVALID_ARGUMENT, astra_rcl_timer_call(nullptr));
    EXPECT_EQ(ASTRA_RCL_RET_INVALID_ARGUMENT, astra_rcl_timer_fini(nullptr));
}
