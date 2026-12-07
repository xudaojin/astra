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
#ifndef ASTRA_PARAMETERS_TEST_PARAMETER_DDS_SUPPORT_HPP_
#define ASTRA_PARAMETERS_TEST_PARAMETER_DDS_SUPPORT_HPP_

// Fixtures of the astra_parameters tests that use the real DDS backend.
//
// The retry and the small domain are not cosmetic: Cyclone DDS derives the
// participant port from the domain id and a participant that was just destroyed
// releases its UDP port asynchronously, so a suite that creates participants
// every few milliseconds must back off (docs/03 D15, astra_rclcpp's test
// support documents the same constraint).

#include <chrono>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>

#include "astra/rclcpp/rclcpp.hpp"

namespace astra_parameters_test
{

    /// The backend plugin this build produced, injected by CMake.
    constexpr char kCycloneBackendPath[] = ASTRA_PARAMETERS_CYCLONEDDS_PLUGIN_PATH;

    /// How long a case waits for the transport before it fails.
    constexpr std::chrono::milliseconds kTransportBudget(8000);

    inline astra::rclcpp::ContextOptions OptionsFor(std::uint32_t domain)
    {
        astra::rclcpp::ContextOptions options;
        options.backend_name = ASTRA_RCL_DEFAULT_BACKEND_NAME;
        // No explicit library path: the loader resolves the backend by name.
        // Pinning the Cyclone plugin here would fight the default (docs/03 D20).
        options.domain_id = domain;
        return options;
    }

    /// Create a context for @p domain, retrying a transient participant bind failure.
    inline astra::rclcpp::Context::SharedPtr MakeContext(std::uint32_t domain)
    {
        std::string last_error;
        int delay_ms = 100;
        for (int attempt = 0; attempt < 12; ++attempt)
        {
            try
            {
                return astra::rclcpp::Context::make_shared(OptionsFor(domain));
            }
            catch (const std::exception& failure)
            {
                last_error = failure.what();
                std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms));
                delay_ms = delay_ms * 2 > 1000 ? 1000 : delay_ms * 2;
            }
        }
        throw std::runtime_error("MakeContext(domain " + std::to_string(domain) +
                                 ") failed after 12 attempts: " + last_error);
    }

    /// Poll @p predicate until it holds or @p budget expires.
    template <typename Predicate>
    bool WaitFor(Predicate predicate, std::chrono::milliseconds budget = kTransportBudget)
    {
        const auto deadline = std::chrono::steady_clock::now() + budget;
        while (std::chrono::steady_clock::now() < deadline)
        {
            if (predicate())
            {
                return true;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        return predicate();
    }

    /// Keep spinning @p executor until @p done holds or the budget expires.
    template <typename Executor, typename Predicate>
    bool SpinUntil(Executor& executor, Predicate done, std::chrono::milliseconds budget = kTransportBudget)
    {
        const auto deadline = std::chrono::steady_clock::now() + budget;
        while (std::chrono::steady_clock::now() < deadline)
        {
            if (done())
            {
                return true;
            }
            executor.spin_once(std::chrono::milliseconds(10));
        }
        return done();
    }

    /// Keep spinning @p executor for @p duration, so a "nothing arrives" assertion
    /// really gives the transport a chance to deliver something.
    template <typename Executor>
    void SpinFor(Executor& executor, std::chrono::milliseconds duration)
    {
        const auto deadline = std::chrono::steady_clock::now() + duration;
        while (std::chrono::steady_clock::now() < deadline)
        {
            executor.spin_once(std::chrono::milliseconds(5));
        }
    }

} // namespace astra_parameters_test

#endif // ASTRA_PARAMETERS_TEST_PARAMETER_DDS_SUPPORT_HPP_
