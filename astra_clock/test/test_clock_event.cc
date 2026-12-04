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
#include <stdexcept>
#include <string>
#include <vector>

#include "astra/clock/clock_event.hpp"

namespace
{

    using astra::clock::ClockEvent;
    using astra::clock::ClockType;
    using astra::clock::Duration;
    using astra::clock::JumpHandler;
    using astra::clock::Time;
    using astra::clock::TimeJump;

    TimeJump make_jump(int64_t before, int64_t after)
    {
        return TimeJump{ClockType::kSimulation, Time::from_nanoseconds(before), Time::from_nanoseconds(after),
                        after > before};
    }

} // namespace

TEST(ClockEventTest, PreCallbacksRunBeforePostCallbacks)
{
    ClockEvent event;
    std::vector<std::string> calls;
    JumpHandler first;
    first.pre_callback = [&calls](const TimeJump&) { calls.push_back("first.pre"); };
    first.post_callback = [&calls](const TimeJump&) { calls.push_back("first.post"); };
    JumpHandler second;
    second.pre_callback = [&calls](const TimeJump&) { calls.push_back("second.pre"); };
    second.post_callback = [&calls](const TimeJump&) { calls.push_back("second.post"); };
    EXPECT_NE(0u, event.add_jump_handler(first));
    EXPECT_NE(0u, event.add_jump_handler(second));

    event.trigger(make_jump(0, 1000));

    const std::vector<std::string> expected = {"first.pre", "second.pre", "first.post", "second.post"};
    EXPECT_EQ(expected, calls);
    EXPECT_EQ(0u, event.failed_callback_count());
}

TEST(ClockEventTest, HandlersSeeTheJumpFields)
{
    ClockEvent event;
    TimeJump observed{ClockType::kSystem, Time(), Time(), false};
    JumpHandler handler;
    handler.pre_callback = [&observed](const TimeJump& jump) { observed = jump; };
    event.add_jump_handler(handler);

    event.trigger(make_jump(500, 100));

    EXPECT_EQ(ClockType::kSimulation, observed.clock_type);
    EXPECT_EQ(500, observed.before.nanoseconds());
    EXPECT_EQ(100, observed.after.nanoseconds());
    EXPECT_FALSE(observed.is_forward);
}

TEST(ClockEventTest, ThresholdSuppressesSmallChanges)
{
    ClockEvent event;
    int pre_calls = 0;
    int post_calls = 0;
    JumpHandler handler;
    handler.threshold = Duration::from_nanoseconds(100);
    handler.pre_callback = [&pre_calls](const TimeJump&) { ++pre_calls; };
    handler.post_callback = [&post_calls](const TimeJump&) { ++post_calls; };
    event.add_jump_handler(handler);

    event.trigger(make_jump(0, 99));
    EXPECT_EQ(0, pre_calls);
    event.trigger(make_jump(0, -99));
    EXPECT_EQ(0, pre_calls);

    event.trigger(make_jump(0, 100));
    EXPECT_EQ(1, pre_calls);
    EXPECT_EQ(1, post_calls);

    event.trigger(make_jump(0, -100));
    EXPECT_EQ(2, pre_calls);
    EXPECT_EQ(2, post_calls);
}

TEST(ClockEventTest, ZeroDeltaIsNotAJump)
{
    ClockEvent event;
    int calls = 0;
    JumpHandler handler;
    handler.pre_callback = [&calls](const TimeJump&) { ++calls; };
    handler.post_callback = [&calls](const TimeJump&) { ++calls; };
    event.add_jump_handler(handler);

    event.trigger(make_jump(7, 7));

    EXPECT_EQ(0, calls);
}

TEST(ClockEventTest, DefaultThresholdReportsAnyChange)
{
    ClockEvent event;
    int calls = 0;
    JumpHandler handler;
    handler.post_callback = [&calls](const TimeJump&) { ++calls; };
    event.add_jump_handler(handler);

    event.trigger(make_jump(5, 6));
    event.trigger(make_jump(5, 4));

    EXPECT_EQ(2, calls);
}

TEST(ClockEventTest, NegativeThresholdBehavesLikeZero)
{
    ClockEvent event;
    int calls = 0;
    JumpHandler handler;
    handler.threshold = Duration::from_nanoseconds(-1000);
    handler.pre_callback = [&calls](const TimeJump&) { ++calls; };
    event.add_jump_handler(handler);

    event.trigger(make_jump(0, 1));

    EXPECT_EQ(1, calls);
}

TEST(ClockEventTest, RemoveHandlerStopsDelivery)
{
    ClockEvent event;
    int kept_calls = 0;
    int removed_calls = 0;
    JumpHandler kept;
    kept.pre_callback = [&kept_calls](const TimeJump&) { ++kept_calls; };
    JumpHandler removed;
    removed.pre_callback = [&removed_calls](const TimeJump&) { ++removed_calls; };
    const ClockEvent::HandlerId kept_id = event.add_jump_handler(kept);
    const ClockEvent::HandlerId removed_id = event.add_jump_handler(removed);
    EXPECT_NE(kept_id, removed_id);

    EXPECT_TRUE(event.remove_jump_handler(removed_id));
    EXPECT_FALSE(event.remove_jump_handler(removed_id));
    EXPECT_FALSE(event.remove_jump_handler(kept_id + 1000));

    event.trigger(make_jump(0, 10));
    EXPECT_EQ(1, kept_calls);
    EXPECT_EQ(0, removed_calls);
}

TEST(ClockEventTest, CallbackRemovingItselfDoesNotDeadlock)
{
    ClockEvent event;
    int pre_calls = 0;
    int post_calls = 0;
    ClockEvent::HandlerId id = 0;
    JumpHandler handler;
    handler.pre_callback = [&event, &id, &pre_calls](const TimeJump&)
    {
        ++pre_calls;
        EXPECT_TRUE(event.remove_jump_handler(id));
    };
    handler.post_callback = [&post_calls](const TimeJump&) { ++post_calls; };
    id = event.add_jump_handler(handler);

    EXPECT_NO_THROW(event.trigger(make_jump(0, 10)));
    EXPECT_EQ(1, pre_calls);
    // Snapshot semantics: the post_callback of the jump already in flight still runs.
    EXPECT_EQ(1, post_calls);

    event.trigger(make_jump(10, 20));
    EXPECT_EQ(1, pre_calls);
    EXPECT_EQ(1, post_calls);
}

TEST(ClockEventTest, HandlerCanRegisterFromCallback)
{
    ClockEvent event;
    int inner_calls = 0;
    ClockEvent::HandlerId inner_id = 0;
    JumpHandler outer;
    outer.pre_callback = [&event, &inner_id, &inner_calls](const TimeJump&)
    {
        JumpHandler inner;
        inner.pre_callback = [&inner_calls](const TimeJump&) { ++inner_calls; };
        inner_id = event.add_jump_handler(inner);
    };
    event.add_jump_handler(outer);

    event.trigger(make_jump(0, 1));
    EXPECT_NE(0u, inner_id);
    EXPECT_EQ(0, inner_calls);

    event.trigger(make_jump(1, 2));
    EXPECT_EQ(1, inner_calls);
}

TEST(ClockEventTest, ThrowingCallbacksAreSwallowedAndCounted)
{
    ClockEvent event;
    JumpHandler handler;
    handler.pre_callback = [](const TimeJump&) { throw std::runtime_error("pre failed"); };
    handler.post_callback = [](const TimeJump&) { throw 42; };
    event.add_jump_handler(handler);

    EXPECT_NO_THROW(event.trigger(make_jump(0, 10)));
    EXPECT_EQ(2u, event.failed_callback_count());

    EXPECT_NO_THROW(event.trigger(make_jump(10, 20)));
    EXPECT_EQ(4u, event.failed_callback_count());
}
