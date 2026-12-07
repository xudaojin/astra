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
#ifndef ASTRA_RCLCPP_PUBLISHER_HPP_
#define ASTRA_RCLCPP_PUBLISHER_HPP_

/// Publisher<T>: the typed writer of one topic (`docs/design/astra_rclcpp.md`
/// §3.2, §3.3).

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <utility>

#include "astra/rcl/publisher.hpp"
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

        /// What publish() does with the transport when an in-process subscription
        /// matched (§3.3, §5.5).
        ///
        /// Both policies deliver the shared_ptr to every matching in-process
        /// subscription exactly once. The in-process path and the transport are
        /// **disjoint by construction**: an in-process subscription has no DDS reader of
        /// its own (§3.4), so no policy can duplicate a sample for one receiver.
        enum class IntraProcessPolicy
        {
            /// The default: deliver in-process **and** publish to the transport.
            ///
            /// No peer can silently miss data, which is the contract that matters for a
            /// distributed system: adding an in-process subscriber never changes what a
            /// process outside this one sees. The cost is one serialization per publish
            /// even when every local subscriber is served in-process.
            kDefault,
            /// Never touch the transport: the topic is local to this process.
            ///
            /// This is the mode that makes publish() free of serialization (§7.2
            /// evidence 1) and keeps the DDS side completely silent (evidence 3). It is
            /// opt-in and its consequence is absolute: **nothing outside this process
            /// ever receives this topic**, and a publish with no matching in-process
            /// subscription is dropped exactly like a DDS publish with no matched reader.
            kIntraProcessOnly,
        };

        /// Per publisher options.
        struct PublisherOptions
        {
            IntraProcessPolicy intra_process = IntraProcessPolicy::kDefault;

            /// TypeSupportHandle to use instead of type_support_of<T>().
            ///
            /// Exists for two callers: a test that wraps the real TypeSupportHandle in a
            /// counting decorator, and a host that owns its type support instances. It is
            /// per entity, because the RclCallScope of §4.2 installs it for the duration of
            /// every astra_rcl call of that entity.
            typesupport::TypeSupportPtr type_support;
        };

        /// The type erased half of a publisher: the rcl handle, the QoS and the key.
        ///
        /// Owns the astra_rcl publisher and one reference to the node state, so the rcl
        /// node outlives the Node object but never the last entity (§3.6). Destroying
        /// the object finishes the rcl publisher, which is what stops the DDS writer.
        class PublisherBase
        {
        public:
            virtual ~PublisherBase();

            PublisherBase(const PublisherBase&) = delete;
            PublisherBase& operator=(const PublisherBase&) = delete;

            /// The topic normalized to a leading '/'.
            const std::string& topic_name() const noexcept { return topic_; }

            /// The profile this publisher was created with.
            const astra_rcl_qos_t& qos() const noexcept { return qos_; }

            /// The node state behind this publisher; never null.
            const std::shared_ptr<detail::NodeImpl>& node_impl() const noexcept { return node_; }

            /// The type identity and byte conversion this publisher uses.
            const typesupport::TypeSupportPtr& type_support() const noexcept { return type_support_; }

            /// False once the rcl publisher was finished (node shut down).
            bool is_valid() const noexcept { return valid_.load(std::memory_order_acquire); }

            /// How many **DDS-side** subscriptions are matched to this publisher right now.
            ///
            /// A snapshot, not a subscription (§3.3): it is one read of the middleware's
            /// matched count and never blocks on discovery. In-process subscriptions do not
            /// appear here — they create no middleware subscription at all (§3.4), which is
            /// exactly what makes this number answer "is anyone outside this process (or on
            /// a DDS reader inside it) listening?".
            ///
            /// 0 also means "the node is gone" (the handle is finished); the error state of
            /// the calling thread then says so.
            std::size_t matched_subscriptions() const;

        protected:
            PublisherBase(std::shared_ptr<detail::NodeImpl> node, const std::string& topic, const QoS& qos,
                          typesupport::TypeSupportPtr type_support, IntraProcessPolicy policy);

            /// Serialize @p message and hand the bytes to the transport.
            ///
            /// Throws RCLError for every failure: a finished node, a serialize failure,
            /// a backend refusal. Called with the concrete message pointer, so the
            /// virtual dispatch stays out of the hot path.
            void publish_raw(const void* message);

            /// The in-process channel this publisher writes to.
            const IntraProcessKey& intra_process_key() const noexcept { return key_; }

            /// Throw NOT_INITIALIZED when the node behind this publisher is finished.
            ///
            /// publish() calls this before it decides anything: a publish that would not
            /// touch the transport (nothing matched, intra-process only) must still fail
            /// loudly on a finished node. "It returned silently because there was nothing
            /// to do" is exactly the class of bug this layer must not have.
            void require_usable() const;

            /// True when this publish call has to reach the transport (§5.5).
            ///
            /// Three inputs, no heuristics: the policy, the matched DDS-side subscribers and
            /// the durability. kIntraProcessOnly never writes; kDefault writes when anyone
            /// can receive on the wire (matched > 0) or when the sample has to outlive the
            /// write for a late joiner (transient-local).
            bool transport_needed() const;

        private:
            std::shared_ptr<detail::NodeImpl> node_;
            typesupport::TypeSupportPtr type_support_;
            astra_rcl_publisher_t handle_{};
            std::string topic_;
            astra_rcl_qos_t qos_{};
            IntraProcessPolicy policy_;
            IntraProcessKey key_;
            std::atomic<bool> valid_{false};
        };

        /// A typed publisher.
        ///
        /// Thread safety: publish() may be called from any number of threads at the same
        /// time; each call is one atomic astra_rcl publish plus one push into every
        /// matching in-process mailbox (§3.6).
        template <typename T>
        class Publisher final : public PublisherBase
        {
        public:
            using SharedPtr = std::shared_ptr<Publisher<T>>;

            /// Internal: created by Node::create_publisher().
            Publisher(std::shared_ptr<detail::NodeImpl> node, const std::string& topic, const QoS& qos,
                      const PublisherOptions& options, typesupport::TypeSupportPtr type_support) :
                PublisherBase(std::move(node), topic, qos, std::move(type_support), options.intra_process)
            {
            }

            /// Publish a copy of @p message.
            ///
            /// The copy is only made when an in-process subscription matched; the transport
            /// path serializes @p message in place, so a caller that publishes to another
            /// process never pays for the shared_ptr.
            void publish(const T& message)
            {
                require_usable();
                const bool in_process = IntraProcessManager::enabled() && HasIntraProcessSubscriber();
                if (in_process)
                {
                    IntraProcessManager::instance().deliver(intra_process_key(), qos(), std::make_shared<T>(message));
                }
                // A publish nobody can receive is dropped without work, exactly like a DDS
                // write with no matched reader (§5.5).
                if (transport_needed())
                {
                    publish_raw(&message);
                }
            }

            /// Publish @p message, keeping one message instance for the in-process path.
            ///
            /// This is the overload that makes the fast path zero-copy observable: every
            /// in-process subscription receives this very pointer, so a receiver's
            /// std::shared_ptr<const T> compares equal to the one published here (§7.2).
            /// Throws RCLError(ASTRA_RCL_RET_INVALID_ARGUMENT) for a null pointer.
            void publish(std::shared_ptr<const T> message)
            {
                if (!message)
                {
                    throw RCLError(ASTRA_RCL_RET_INVALID_ARGUMENT, "Publisher::publish: the message is null");
                }
                require_usable();
                const bool in_process = IntraProcessManager::enabled() && HasIntraProcessSubscriber();
                if (in_process)
                {
                    IntraProcessManager::instance().deliver(intra_process_key(), qos(),
                                                            std::static_pointer_cast<const void>(message));
                }
                if (transport_needed())
                {
                    publish_raw(message.get());
                }
            }

        private:
            bool HasIntraProcessSubscriber() const
            {
                return IntraProcessManager::instance().matching_subscribers(intra_process_key(), qos()) > 0;
            }
        };

    } // namespace rclcpp
} // namespace astra

#endif // ASTRA_RCLCPP_PUBLISHER_HPP_
