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
#ifndef ASTRA_RCLCPP_INTRA_PROCESS_MANAGER_HPP_
#define ASTRA_RCLCPP_INTRA_PROCESS_MANAGER_HPP_

/// The in-process fast path: one shared_ptr handed from a publisher to every
/// matching subscription, with no serialization and no DDS
/// (`docs/design/astra_rclcpp.md` §3.3, §4.3).

#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "astra/rcl/guard_condition.hpp"
#include "astra/rcl/types.hpp"

namespace astra
{
    namespace rclcpp
    {

        class Context;

        /// The identity of one in-process channel (§4.3).
        ///
        /// All four fields have to agree for a subscription to match a publisher:
        /// the context (so two domains of one process never mix), the topic normalized
        /// to a leading '/', and the type identity the wire protocol uses
        /// (docs/02-wire-protocol.md §3, §5) — the same triple the DDS side matches on.
        struct IntraProcessKey
        {
            const Context* context = nullptr;
            std::string topic;
            std::string type_name;
            std::string schema_hash;

            bool operator==(const IntraProcessKey& other) const noexcept
            {
                return context == other.context && topic == other.topic && type_name == other.type_name &&
                    schema_hash == other.schema_hash;
            }
        };

        /// Hash for IntraProcessKey; equality is operator== above.
        struct IntraProcessKeyHash
        {
            std::size_t operator()(const IntraProcessKey& key) const noexcept;
        };

        /// The bounded queue of one subscription on the in-process path.
        ///
        /// The queue is bounded by the subscription's own depth, so the in-process path
        /// keeps exactly the "depth samples, oldest dropped" semantics the QoS asks for
        /// (§3.3). It is a mailbox, not a callback runner: the publisher's thread pushes
        /// the shared_ptr, the executor's thread pops it and invokes the user callback.
        ///
        /// Thread safety: push() and take() may be called concurrently from any number
        /// of threads; queued() and dropped() are snapshots.
        class IntraProcessSubscriber
        {
        public:
            /// @param depth   how many samples the mailbox holds before dropping oldest
            /// @param keep_all  when true the depth is the module wide keep-all bound
            IntraProcessSubscriber(IntraProcessKey key, astra_rcl_qos_t qos, std::size_t depth, bool keep_all);

            const IntraProcessKey& key() const noexcept { return key_; }

            /// The QoS this subscription asked for; the publisher's side is compared
            /// against it when matching.
            const astra_rcl_qos_t& qos() const noexcept { return qos_; }

            /// Append @p message, dropping the oldest sample when the mailbox is full.
            void push(std::shared_ptr<const void> message);

            /// Pop the oldest sample; false when the mailbox is empty.
            bool take(std::shared_ptr<const void>* message);

            std::size_t queued() const;
            std::size_t capacity() const noexcept { return capacity_; }

            /// Number of samples dropped because the mailbox was full.
            std::uint64_t dropped() const;

        private:
            IntraProcessKey key_;
            astra_rcl_qos_t qos_{};
            std::size_t capacity_;
            mutable std::mutex mutex_;
            std::deque<std::shared_ptr<const void>> queue_;
            std::uint64_t dropped_{0};
        };

        /// The process-wide registry that makes publish() reach a local subscription
        /// without touching the transport (§4.3).
        ///
        /// One instance for the process (a shared library, so there is exactly one; see
        /// docs/03 D12). Publishers look up the subscriptions whose key and QoS they
        /// match, push the shared_ptr into each mailbox and wake the executors that
        /// registered a guard condition here.
        ///
        /// Thread safety: every method may be called from any thread. The internal mutex
        /// is held while wakeups are triggered, which is what keeps a guard condition
        /// from being destroyed while a delivery is waking it; astra_rcl's trigger never
        /// calls back into this manager, so the lock cannot be re-entered.
        class IntraProcessManager
        {
        public:
            static IntraProcessManager& instance();

            IntraProcessManager(const IntraProcessManager&) = delete;
            IntraProcessManager& operator=(const IntraProcessManager&) = delete;

            /// True when this build has the in-process path enabled
            /// (ASTRA_ENABLE_INTRAPROCESS, docs/00-system-architecture.md §9).
            static bool enabled() noexcept;

            void add_subscriber(const std::shared_ptr<IntraProcessSubscriber>& subscriber);
            void remove_subscriber(IntraProcessSubscriber* subscriber);

            /// How many live subscriptions match @p key and accept @p qos.
            std::size_t matching_subscribers(const IntraProcessKey& key, const astra_rcl_qos_t& qos) const;

            /// Push @p message into every matching mailbox; returns how many got it.
            std::size_t deliver(const IntraProcessKey& key, const astra_rcl_qos_t& qos,
                                std::shared_ptr<const void> message);

            /// Watch @p guard so that a delivery wakes the waiting executor.
            void add_wakeup(astra_rcl_guard_condition_t* guard);
            void remove_wakeup(astra_rcl_guard_condition_t* guard);

            /// Live subscriptions, for diagnostics and tests.
            std::size_t subscriber_count() const;

        private:
            IntraProcessManager() = default;
            ~IntraProcessManager();

            /// Wakes every registered guard; the caller must hold mutex_.
            void TriggerWakeupsLocked() noexcept;

            mutable std::mutex mutex_;
            std::unordered_map<IntraProcessKey, std::vector<std::weak_ptr<IntraProcessSubscriber>>, IntraProcessKeyHash>
                subscribers_;
            std::vector<astra_rcl_guard_condition_t*> wakeups_;
        };

    } // namespace rclcpp
} // namespace astra

#endif // ASTRA_RCLCPP_INTRA_PROCESS_MANAGER_HPP_
