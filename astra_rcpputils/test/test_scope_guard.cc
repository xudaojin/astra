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
#include <utility>

#include "astra/rcpputils/scope_guard.hpp"

namespace rcpputils = astra::rcpputils;

TEST(ScopeGuardTest, RunsOnceOnNormalExit)
{
    int runs = 0;
    {
        auto guard = rcpputils::make_scope_guard([&runs]() { ++runs; });
        (void)guard;
        EXPECT_EQ(0, runs);
    }
    EXPECT_EQ(1, runs);
}

TEST(ScopeGuardTest, RunsOnceOnEarlyReturn)
{
    int runs = 0;
    const auto function = [&runs]() -> int
    {
        auto guard = rcpputils::make_scope_guard([&runs]() { ++runs; });
        (void)guard;
        return 7;
    };
    EXPECT_EQ(7, function());
    EXPECT_EQ(1, runs);
}

TEST(ScopeGuardTest, RunsOnceWhenAnExceptionEscapes)
{
    int runs = 0;
    EXPECT_THROW(
        {
            auto guard = rcpputils::make_scope_guard([&runs]() { ++runs; });
            (void)guard;
            throw std::runtime_error("boom");
        },
        std::runtime_error);
    EXPECT_EQ(1, runs);
}

TEST(ScopeGuardTest, DismissSkipsTheCallable)
{
    int runs = 0;
    {
        auto guard = rcpputils::make_scope_guard([&runs]() { ++runs; });
        guard.dismiss();
        EXPECT_EQ(0, runs);
    }
    EXPECT_EQ(0, runs);
}

TEST(ScopeGuardTest, MoveTransfersTheObligation)
{
    int runs = 0;
    {
        auto source = rcpputils::make_scope_guard([&runs]() { ++runs; });
        {
            auto target = std::move(source);
            (void)target;
            EXPECT_EQ(0, runs);
        }
        EXPECT_EQ(1, runs);
        // Destroying the moved-from guard must not run the callable again.
    }
    EXPECT_EQ(1, runs);
}

TEST(ScopeGuardTest, CallableMayCaptureStateByReference)
{
    int value = 5;
    {
        auto guard = rcpputils::make_scope_guard([&value]() { value = 42; });
        (void)guard;
        EXPECT_EQ(5, value);
    }
    EXPECT_EQ(42, value);
}
