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
#ifndef ASTRA_COMPONENTS_TEST_COMPONENTS_TEST_SUPPORT_HPP_
#define ASTRA_COMPONENTS_TEST_COMPONENTS_TEST_SUPPORT_HPP_

// Fixtures of the astra_components loader/container tests: a backend-owning
// context (the container needs a real Node), a spin-until helper and the
// in-process subscription options used by the publish assertion.

#include <chrono>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <thread>

#include "astra/rclcpp/rclcpp.hpp"

namespace astra_components_test
{

    /// The backend plugin this build produced, injected by CMake.
    constexpr char kCycloneBackendPath[] = ASTRA_COMPONENTS_CYCLONEDDS_PLUGIN_PATH;

    /// A low domain, per docs/03 D15 (Cyclone derives ports from the domain, and
    /// large ids collide with the kernel's ephemeral range).
    constexpr std::uint32_t kDomain = 3;

    /// How long a case waits for the transport before it fails.
    constexpr std::chrono::milliseconds kTransportBudget(8000);

    inline astra::rclcpp::Context::SharedPtr MakeContext()
    {
        astra::rclcpp::ContextOptions options;
        options.backend_name = ASTRA_RCL_DEFAULT_BACKEND_NAME;
        // No explicit library path: the loader resolves the backend by name.
        // Pinning the Cyclone plugin here would fight the default (docs/03 D20).
        options.domain_id = kDomain;

        std::string last_error;
        int delay_ms = 100;
        for (int attempt = 0; attempt < 12; ++attempt)
        {
            try
            {
                return astra::rclcpp::Context::make_shared(options);
            }
            catch (const std::exception& failure)
            {
                last_error = failure.what();
                // A participant that was just destroyed releases its UDP port
                // asynchronously, so the next bind can still find it taken.
                std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms));
                delay_ms = delay_ms * 2 > 1000 ? 1000 : delay_ms * 2;
            }
        }
        throw std::runtime_error("MakeContext(domain " + std::to_string(kDomain) +
                                 ") failed after 12 attempts: " + last_error);
    }

    /// The in-process subscription half of the fast path (docs/03 D14): no DDS
    /// reader, so the sample must arrive through the container node's process.
    inline astra::rclcpp::SubscriptionOptions IntraProcessSubscription()
    {
        astra::rclcpp::SubscriptionOptions options;
        options.use_intra_process = true;
        return options;
    }

    /// Keep spinning @p spinner (an Executor or a ComponentContainer) until
    /// @p done holds or the budget expires.
    template <typename Spinner, typename Predicate>
    bool SpinUntil(Spinner& spinner, Predicate done, std::chrono::milliseconds budget = kTransportBudget)
    {
        const auto deadline = std::chrono::steady_clock::now() + budget;
        while (std::chrono::steady_clock::now() < deadline)
        {
            if (done())
            {
                return true;
            }
            spinner.spin_once(std::chrono::milliseconds(10));
        }
        return done();
    }

} // namespace astra_components_test

#endif // ASTRA_COMPONENTS_TEST_COMPONENTS_TEST_SUPPORT_HPP_
