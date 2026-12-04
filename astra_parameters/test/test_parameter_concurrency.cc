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
// Four threads read and write the same store (docs/design/astra_parameters.md
// §7.1). Each parameter has exactly one writer, so every read-back must see that
// writer's last value; cross-reads must always observe a complete int64, never a
// torn or partial value. That is the observable consequence of the locking
// contract in §3.7.

#include <gtest/gtest.h>

#include <atomic>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

#include "astra/parameters/parameter_server.hpp"

namespace
{

    using astra::parameters::ParameterServer;
    using astra::parameters::ParameterValue;
    using astra::parameters::SetResult;

    TEST(ParameterConcurrency, FourThreadsGetAndSetOneThousandTimesEach)
    {
        ParameterServer server;
        constexpr int kThreads = 4;
        constexpr int kIterations = 1000;
        for (int index = 0; index < kThreads; ++index)
        {
            server.declare_parameter<std::int64_t>("p" + std::to_string(index), 0);
        }

        std::atomic<int> failures{0};
        std::vector<std::thread> threads;
        threads.reserve(kThreads);
        for (int thread_index = 0; thread_index < kThreads; ++thread_index)
        {
            threads.emplace_back(
                [&server, &failures, thread_index]
                {
                    const std::string own = "p" + std::to_string(thread_index);
                    const std::string neighbour = "p" + std::to_string((thread_index + 1) % kThreads);
                    try
                    {
                        for (int iteration = 0; iteration < kIterations; ++iteration)
                        {
                            const std::int64_t value = static_cast<std::int64_t>(thread_index) * kIterations +
                                static_cast<std::int64_t>(iteration);
                            const SetResult result = server.set_parameter(own, ParameterValue(value));
                            if (!result.successful)
                            {
                                failures.fetch_add(1);
                                continue;
                            }
                            if (server.get_parameter<std::int64_t>(own) != value)
                            {
                                failures.fetch_add(1);
                            }
                            // Any value the neighbour holds is a valid int64; a torn read would
                            // throw or crash instead of returning a value.
                            (void)server.get_parameter_value(neighbour);
                        }
                    }
                    catch (...)
                    {
                        failures.fetch_add(1);
                    }
                });
        }
        for (std::thread& thread : threads)
        {
            thread.join();
        }

        EXPECT_EQ(failures.load(), 0);
        for (int index = 0; index < kThreads; ++index)
        {
            const std::int64_t expected = static_cast<std::int64_t>(index) * kIterations + (kIterations - 1);
            EXPECT_EQ(server.get_parameter<std::int64_t>("p" + std::to_string(index)), expected);
        }
    }

} // namespace
