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
#ifndef ASTRA_RCLCPP_TEST_RCLCPP_TEST_SUPPORT_HPP_
#define ASTRA_RCLCPP_TEST_RCLCPP_TEST_SUPPORT_HPP_

// Shared fixtures of the astra_rclcpp test suite.

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "astra/rclcpp/rclcpp.hpp"

namespace astra_rclcpp_test
{

    /// The backend plugin this build produced, injected by CMake.
    constexpr char kCycloneBackendPath[] = ASTRA_RCLCPP_CYCLONEDDS_PLUGIN_PATH;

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

    /// Create a context for @p domain, retrying a transient backend failure.
    ///
    /// Why this exists: Cyclone DDS picks an ephemeral UDP port for the participant's
    /// unicast locator, and a process that starts right after a previous one exited can
    /// find that port still taken ("failed to bind ... address in use"), which the
    /// backend reports as kBackendFailure. astra_rclcpp must NOT retry this itself --
    /// retrying inside init() would hide a real failure and delay every start -- so the
    /// retry belongs to the caller, and a test suite that creates a participant every
    /// few milliseconds is exactly such a caller.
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
                // A participant that was just destroyed releases its UDP port asynchronously,
                // and this host runs hundreds of UDP sockets, so the next bind can still find
                // the port taken. Back off progressively (100 ms .. 1 s) instead of hammering.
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

    /// Publish @p message repeatedly until @p done holds or the budget expires.
    ///
    /// A volatile reader (the default) only sees what was published after it matched,
    /// so a single publish before discovery finished would be lost.
    template <typename Publisher, typename Executor, typename Message, typename Predicate>
    bool PublishUntil(Publisher& publisher, Executor& executor, const Message& message, Predicate done,
                      std::chrono::milliseconds budget = kTransportBudget)
    {
        const auto deadline = std::chrono::steady_clock::now() + budget;
        while (std::chrono::steady_clock::now() < deadline)
        {
            publisher->publish(message);
            executor.spin_once(std::chrono::milliseconds(20));
            if (done())
            {
                return true;
            }
        }
        return done();
    }

    /// Subscription options of the in-process fast path: no DDS reader (§3.4).
    inline astra::rclcpp::SubscriptionOptions IntraProcessSubscription()
    {
        astra::rclcpp::SubscriptionOptions options;
        options.use_intra_process = true;
        return options;
    }

    /// Publisher options of an in-process-only topic (no serialization at all).
    inline astra::rclcpp::PublisherOptions IntraProcessOnlyPublisher()
    {
        astra::rclcpp::PublisherOptions options;
        options.intra_process = astra::rclcpp::IntraProcessPolicy::kIntraProcessOnly;
        return options;
    }

    /// A TypeSupportHandle decorator that counts the byte conversions this layer performs.
    ///
    /// This is the evidence of docs/design/astra_rclcpp.md §7.2: a sample delivered
    /// in-process must never reach serialize(), and a sample delivered over the
    /// transport must. It forwards everything to the real TypeSupportHandle, so the bytes
    /// on the wire stay identical.
    class CountingTypeSupport final : public astra::typesupport::TypeSupportHandle
    {
    public:
        explicit CountingTypeSupport(astra::typesupport::TypeSupportPtr inner) : inner_(std::move(inner)) {}

        const char* type_name() const override { return inner_->type_name(); }
        const char* schema_hash() const override { return inner_->schema_hash(); }

        bool serialize(const void* message, std::vector<std::uint8_t>& buffer) const override
        {
            serialize_calls_.fetch_add(1, std::memory_order_relaxed);
            return inner_->serialize(message, buffer);
        }

        bool deserialize(const std::uint8_t* data, std::size_t size, void* message) const override
        {
            deserialize_calls_.fetch_add(1, std::memory_order_relaxed);
            return inner_->deserialize(data, size, message);
        }

        std::unique_ptr<void, astra::typesupport::MessageDeleter> create_message() const override
        {
            return inner_->create_message();
        }

        int serialize_calls() const { return serialize_calls_.load(std::memory_order_relaxed); }
        int deserialize_calls() const { return deserialize_calls_.load(std::memory_order_relaxed); }

    private:
        astra::typesupport::TypeSupportPtr inner_;
        mutable std::atomic<int> serialize_calls_{0};
        mutable std::atomic<int> deserialize_calls_{0};
    };

    /// A counting wrapper around the TypeSupportHandle of @p T.
    template <typename T>
    std::shared_ptr<CountingTypeSupport> MakeCountingTypeSupport()
    {
        return std::make_shared<CountingTypeSupport>(astra::rclcpp::type_support_of<T>());
    }

} // namespace astra_rclcpp_test

#endif // ASTRA_RCLCPP_TEST_RCLCPP_TEST_SUPPORT_HPP_
