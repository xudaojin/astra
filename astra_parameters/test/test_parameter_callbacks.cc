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
// On-set-parameters callbacks: veto semantics, whole-batch atomicity, ordering
// and exception handling (docs/design/astra_parameters.md §5.2).

#include <gtest/gtest.h>

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

#include "astra/parameters/parameter_server.hpp"

namespace
{

    using astra::parameters::OnSetCallback;
    using astra::parameters::ParameterError;
    using astra::parameters::ParameterServer;
    using astra::parameters::ParameterUpdate;
    using astra::parameters::ParameterValue;
    using astra::parameters::SetResult;

    TEST(ParameterCallbacks, VetoKeepsTheOldValueAndReportsItsReason)
    {
        ParameterServer server;
        server.declare_parameter<std::int64_t>("count", 1);
        server.add_on_set_parameters_callback(
            [](const std::vector<ParameterValue>& values)
            {
                if (values.front().as_int64() > 100)
                {
                    return SetResult{false, "count must be <= 100"};
                }
                return SetResult{true, std::string()};
            });

        EXPECT_TRUE(server.set_parameter("count", ParameterValue(std::int64_t{100})).successful);
        const SetResult rejected = server.set_parameter("count", ParameterValue(std::int64_t{101}));
        EXPECT_FALSE(rejected.successful);
        EXPECT_EQ(rejected.reason, "count must be <= 100");
        EXPECT_EQ(server.get_parameter<std::int64_t>("count"), 100);
    }

    TEST(ParameterCallbacks, OneVetoKeepsTheWholeBatchOut)
    {
        ParameterServer server;
        server.declare_parameter<std::int64_t>("a", 1);
        server.declare_parameter<std::int64_t>("b", 2);
        server.add_on_set_parameters_callback(
            [](const std::vector<ParameterValue>& values)
            {
                for (const ParameterValue& value : values)
                {
                    if (value.as_int64() == 999)
                    {
                        return SetResult{false, "999 is forbidden"};
                    }
                }
                return SetResult{true, std::string()};
            });

        const std::vector<ParameterUpdate> poisoned{
            {"a", ParameterValue(std::int64_t{10})},
            {"b", ParameterValue(std::int64_t{999})},
        };
        const SetResult rejected = server.set_parameters(poisoned);
        EXPECT_FALSE(rejected.successful);
        EXPECT_EQ(rejected.reason, "999 is forbidden");
        // Neither the accepted-looking first update nor the rejected second landed.
        EXPECT_EQ(server.get_parameter<std::int64_t>("a"), 1);
        EXPECT_EQ(server.get_parameter<std::int64_t>("b"), 2);

        const std::vector<ParameterUpdate> accepted{
            {"a", ParameterValue(std::int64_t{10})},
            {"b", ParameterValue(std::int64_t{20})},
        };
        EXPECT_TRUE(server.set_parameters(accepted).successful);
        EXPECT_EQ(server.get_parameter<std::int64_t>("a"), 10);
        EXPECT_EQ(server.get_parameter<std::int64_t>("b"), 20);
    }

    TEST(ParameterCallbacks, NoOpSetDoesNotInvokeACallback)
    {
        ParameterServer server;
        server.declare_parameter<std::int64_t>("count", 5);
        int calls = 0;
        server.add_on_set_parameters_callback(
            [&calls](const std::vector<ParameterValue>&)
            {
                ++calls;
                return SetResult{false, "a callback that would reject everything"};
            });

        EXPECT_TRUE(server.set_parameter("count", ParameterValue(std::int64_t{5})).successful);
        EXPECT_EQ(calls, 0);
        EXPECT_EQ(server.get_parameter<std::int64_t>("count"), 5);
    }

    TEST(ParameterCallbacks, DeclarationDoesNotInvokeACallback)
    {
        ParameterServer server;
        server.declare_parameter<std::int64_t>("count", 5);
        int calls = 0;
        server.add_on_set_parameters_callback(
            [&calls](const std::vector<ParameterValue>&)
            {
                ++calls;
                return SetResult{true, std::string()};
            });
        server.declare_parameter<std::int64_t>("other", 6);
        EXPECT_EQ(calls, 0);
        EXPECT_EQ(server.get_parameter<std::int64_t>("other"), 6);
    }

    TEST(ParameterCallbacks, CallbacksRunInOrderAndTheFirstVetoWins)
    {
        ParameterServer server;
        server.declare_parameter<std::int64_t>("count", 1);
        std::vector<std::string> calls;
        server.add_on_set_parameters_callback(
            [&calls](const std::vector<ParameterValue>&)
            {
                calls.push_back("first");
                return SetResult{false, "first reason"};
            });
        server.add_on_set_parameters_callback(
            [&calls](const std::vector<ParameterValue>&)
            {
                calls.push_back("second");
                return SetResult{false, "second reason"};
            });

        const SetResult result = server.set_parameter("count", ParameterValue(std::int64_t{2}));
        EXPECT_FALSE(result.successful);
        EXPECT_EQ(result.reason, "first reason");
        ASSERT_EQ(calls.size(), 1U);
        EXPECT_EQ(calls.front(), "first");
        EXPECT_EQ(server.get_parameter<std::int64_t>("count"), 1);
    }

    TEST(ParameterCallbacks, CallbackSeesTheChangedValuesInRequestOrder)
    {
        ParameterServer server;
        server.declare_parameter<std::int64_t>("a", 1);
        server.declare_parameter<std::int64_t>("b", 2);
        server.declare_parameter<std::int64_t>("c", 3);

        std::vector<std::int64_t> seen;
        server.add_on_set_parameters_callback(
            [&seen](const std::vector<ParameterValue>& values)
            {
                seen.clear();
                for (const ParameterValue& value : values)
                {
                    seen.push_back(value.as_int64());
                }
                return SetResult{true, std::string()};
            });

        const std::vector<ParameterUpdate> updates{
            {"a", ParameterValue(std::int64_t{10})},
            {"c", ParameterValue(std::int64_t{30})},
            {"b", ParameterValue(std::int64_t{20})},
        };
        EXPECT_TRUE(server.set_parameters(updates).successful);
        EXPECT_EQ(seen, std::vector<std::int64_t>({10, 30, 20}));
    }

    TEST(ParameterCallbacks, CallbackMayReadTheStoreAndSeesThePreBatchValue)
    {
        ParameterServer server;
        server.declare_parameter<std::int64_t>("count", 5);
        std::int64_t observed = 0;
        server.add_on_set_parameters_callback(
            [&observed, &server](const std::vector<ParameterValue>&)
            {
                observed = server.get_parameter<std::int64_t>("count");
                return SetResult{true, std::string()};
            });

        EXPECT_TRUE(server.set_parameter("count", ParameterValue(std::int64_t{6})).successful);
        EXPECT_EQ(observed, 5);
        EXPECT_EQ(server.get_parameter<std::int64_t>("count"), 6);
    }

    TEST(ParameterCallbacks, AThrowingCallbackIsAVeto)
    {
        ParameterServer server;
        server.declare_parameter<std::int64_t>("count", 1);
        server.add_on_set_parameters_callback([](const std::vector<ParameterValue>&) -> SetResult
                                              { throw std::runtime_error("validator exploded"); });

        const SetResult result = server.set_parameter("count", ParameterValue(std::int64_t{2}));
        EXPECT_FALSE(result.successful);
        EXPECT_NE(result.reason.find("validator exploded"), std::string::npos);
        EXPECT_EQ(server.get_parameter<std::int64_t>("count"), 1);
    }

    TEST(ParameterCallbacks, CallbackCanBeRemoved)
    {
        ParameterServer server;
        server.declare_parameter<std::int64_t>("count", 1);
        int calls = 0;
        const ParameterServer::CallbackHandle handle = server.add_on_set_parameters_callback(
            [&calls](const std::vector<ParameterValue>&)
            {
                ++calls;
                return SetResult{false, "always no"};
            });

        EXPECT_FALSE(server.set_parameter("count", ParameterValue(std::int64_t{2})).successful);
        EXPECT_EQ(calls, 1);

        EXPECT_TRUE(server.remove_on_set_parameters_callback(handle));
        EXPECT_FALSE(server.remove_on_set_parameters_callback(handle));
        EXPECT_TRUE(server.set_parameter("count", ParameterValue(std::int64_t{2})).successful);
        EXPECT_EQ(calls, 1);
        EXPECT_EQ(server.get_parameter<std::int64_t>("count"), 2);
    }

    TEST(ParameterCallbacks, EmptyCallbackIsRejected)
    {
        ParameterServer server;
        EXPECT_THROW(server.add_on_set_parameters_callback(OnSetCallback()), ParameterError);
    }

} // namespace
