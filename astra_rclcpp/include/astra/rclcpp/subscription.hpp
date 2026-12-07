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
#ifndef ASTRA_RCLCPP_SUBSCRIPTION_HPP_
#define ASTRA_RCLCPP_SUBSCRIPTION_HPP_

/// Subscription<T>: the typed reader of one topic (`docs/design/astra_rclcpp.md`
/// §3.2, §3.3).

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <type_traits>
#include <utility>

#include "astra/rcl/subscription.hpp"
#include "astra/rclcpp/callback_group.hpp"
#include "astra/rclcpp/detail/node_impl.hpp"
#include "astra/rclcpp/detail/rcl_call_scope.hpp"
#include "astra/rclcpp/detail/type_support_bridge.hpp"
#include "astra/rclcpp/exceptions.hpp"
#include "astra/rclcpp/intra_process_manager.hpp"
#include "astra/rclcpp/qos.hpp"
#include "astra/typesupport/type_support.hpp"

namespace astra
{
    namespace rclcpp
    {
        namespace detail
        {

            /// Detects a Clear() member on the message type.
            ///
            /// A typed subscription takes every sample into one reused probe object, so after
            /// the sample was moved out the probe has to be emptied. A generated IDL
            /// aggregate has no such member and is emptied by assigning a default constructed
            /// value; a message type that offers Clear() (a hand written type behind an ADL
            /// astra_msg_type_support() hook, §3.9) empties itself. This trait is the whole
            /// difference: the take path below stays one implementation.
            template <typename T, typename = void>
            struct HasClear : std::false_type
            {
            };

            template <typename T>
            struct HasClear<T, std::void_t<decltype(std::declval<T&>().Clear())>> : std::true_type
            {
            };

        } // namespace detail

        /// Per subscription options.
        struct SubscriptionOptions
        {
            /// Take part in the in-process fast path. Default **false**: the transport is
            /// the source of this subscription.
            ///
            /// Enabling it makes the subscription **local to this process**: it creates no
            /// DDS reader at all and is fed only by publishers of the same context that
            /// match its topic and type identity (§3.4). That is the structure that makes
            /// "exactly one delivery per receiver" true by construction — an in-process
            /// subscription cannot also take the same sample back from its own reader
            /// (§5.5).
            ///
            /// Consequences, both intended:
            ///  - a sample published by another process never reaches this subscription;
            ///  - a local publish reaches it even when the publisher never touches DDS.
            /// A host that needs both creates two subscriptions: one with this flag and a
            /// second with it cleared.
            bool use_intra_process = false;

            /// The callback group of the subscription; null means the node's default
            /// group (mutually exclusive, shared by all entities of that node).
            CallbackGroup::SharedPtr callback_group;

            /// Samples the backend may buffer; 0 derives it from the QoS
            /// (keep-last: depth, keep-all: 1024).
            std::size_t buffer_capacity = 0;

            /// TypeSupportHandle to use instead of type_support_of<T>().
            typesupport::TypeSupportPtr type_support;
        };

        /// The type erased half of a subscription.
        ///
        /// Holds the astra_rcl subscription, the in-process mailbox and the callback
        /// group. A subscription does not own a callback: the derived template supplies
        /// the typed dispatch, the executor decides on which thread it runs.
        class SubscriptionBase
        {
        public:
            virtual ~SubscriptionBase();

            SubscriptionBase(const SubscriptionBase&) = delete;
            SubscriptionBase& operator=(const SubscriptionBase&) = delete;

            const std::string& topic_name() const noexcept { return topic_; }
            const astra_rcl_qos_t& qos() const noexcept { return qos_; }
            const std::shared_ptr<CallbackGroup>& callback_group() const noexcept { return group_; }
            const std::shared_ptr<detail::NodeImpl>& node_impl() const noexcept { return node_; }
            const typesupport::TypeSupportPtr& type_support() const noexcept { return type_support_; }
            bool is_valid() const noexcept { return valid_.load(std::memory_order_acquire); }

            /// False for an in-process-only subscription: it has no DDS reader, so an
            /// executor must neither put it into a wait set nor take from it (§3.4).
            bool has_transport() const noexcept { return handle_.impl != nullptr; }

            /// Pop one sample delivered over the transport into a message of the concrete
            /// type. False when there is none; a dropped sample is logged and counted, it
            /// never throws out of an executor (§5.1).
            virtual bool take_transport_message(std::shared_ptr<const void>* message) = 0;

            /// Invoke the user callback for one message; called by the executor.
            virtual void dispatch_message(const std::shared_ptr<const void>& message) = 0;

            /// Pop one sample delivered in-process (no serialization happened).
            bool take_intra_process_message(std::shared_ptr<const void>* message);

            /// The mutex that keeps this entity's callbacks in FIFO order.
            std::mutex& execution_mutex() noexcept { return execution_mutex_; }

            const IntraProcessKey& intra_process_key() const noexcept { return key_; }

            astra_rcl_subscription_t* handle() noexcept { return &handle_; }

            /// Samples dropped because the take failed (type mismatch, decode error).
            std::uint64_t take_error_count() const noexcept { return take_errors_.load(std::memory_order_relaxed); }

        protected:
            SubscriptionBase(std::shared_ptr<detail::NodeImpl> node, const std::string& topic, const QoS& qos,
                             const SubscriptionOptions& options, typesupport::TypeSupportPtr type_support);

            /// One astra_rcl_take into @p message, with the node lock and the
            /// RclCallScope of this subscription held.
            astra_rcl_ret_t take_into(void* message, bool* taken);

            /// Log and count a failed take without throwing.
            void record_take_error(astra_rcl_ret_t code);

        private:
            static std::size_t DeriveCapacity(const astra_rcl_qos_t& qos, std::size_t requested);

            std::shared_ptr<detail::NodeImpl> node_;
            typesupport::TypeSupportPtr type_support_;
            astra_rcl_subscription_t handle_{};
            std::string topic_;
            astra_rcl_qos_t qos_{};
            std::shared_ptr<CallbackGroup> group_;
            std::shared_ptr<IntraProcessSubscriber> intra_process_subscriber_;
            IntraProcessKey key_;
            std::mutex execution_mutex_;
            std::atomic<bool> valid_{false};
            std::atomic<std::uint64_t> take_errors_{0};
        };

        /// A typed subscription with a callback.
        ///
        /// The callback receives `std::shared_ptr<const T>` and must not modify the
        /// message: on the in-process path it is the publisher's very object, shared
        /// with every other receiver (§5.6). The `const T&` overload exists for callers
        /// that only read, and hands out the same object.
        ///
        /// Callback thread: never the thread that called publish(). The executor that
        /// owns the node runs it, so "no user code runs inside publish()" holds on both
        /// paths (§3.3).
        template <typename T>
        class Subscription final : public SubscriptionBase
        {
        public:
            using SharedPtr = std::shared_ptr<Subscription<T>>;
            using SharedPtrCallback = std::function<void(std::shared_ptr<const T>)>;
            using ConstReferenceCallback = std::function<void(const T&)>;

            /// Internal: created by Node::create_subscription(); exactly one callback is
            /// non-null.
            Subscription(std::shared_ptr<detail::NodeImpl> node, const std::string& topic, const QoS& qos,
                         const SubscriptionOptions& options, typesupport::TypeSupportPtr type_support,
                         SharedPtrCallback pointer_callback, ConstReferenceCallback reference_callback) :
                SubscriptionBase(std::move(node), topic, qos, options, std::move(type_support)),
                by_pointer_(std::move(pointer_callback)), by_reference_(std::move(reference_callback))
            {
            }

            bool take_transport_message(std::shared_ptr<const void>* message) override
            {
                if (!has_transport())
                {
                    return false;
                }
                if (!probe_)
                {
                    probe_ = std::make_unique<T>();
                }
                bool taken = false;
                const astra_rcl_ret_t code = take_into(static_cast<void*>(probe_.get()), &taken);
                if (code != ASTRA_RCL_RET_OK)
                {
                    record_take_error(code);
                    return false;
                }
                if (!taken)
                {
                    return false;
                }
                // Move the sample out of the reusable probe, so a take that finds nothing
                // allocates nothing (§4.4).
                auto delivered = std::make_shared<T>(std::move(*probe_));
                if constexpr (detail::HasClear<T>::value)
                {
                    probe_->Clear();
                }
                else
                {
                    // An IDL aggregate: a moved-from aggregate is valid but unspecified, and
                    // assigning a fresh default keeps the probe empty for the next take.
                    *probe_ = T{};
                }
                *message = std::move(delivered);
                return true;
            }

            void dispatch_message(const std::shared_ptr<const void>& message) override
            {
                std::shared_ptr<const T> typed = std::static_pointer_cast<const T>(message);
                if (by_pointer_)
                {
                    by_pointer_(std::move(typed));
                    return;
                }
                by_reference_(*typed);
            }

        private:
            std::unique_ptr<T> probe_;
            SharedPtrCallback by_pointer_;
            ConstReferenceCallback by_reference_;
        };

    } // namespace rclcpp
} // namespace astra

#endif // ASTRA_RCLCPP_SUBSCRIPTION_HPP_
