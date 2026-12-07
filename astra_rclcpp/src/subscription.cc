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
#include "astra/rclcpp/subscription.hpp"

#include <algorithm>
#include <shared_mutex>
#include <string>
#include <utility>

#include "astra/logging/alog.hpp"
#include "astra/rcl/errors.hpp"

namespace astra
{
    namespace rclcpp
    {
        namespace
        {

            /// Samples the backend may buffer when the caller did not choose a capacity.
            constexpr std::size_t kKeepAllBufferCapacity = 1024;

            /// The longest topic name astra_rcl accepts, in bytes (docs/02-wire-protocol.md §3).
            constexpr std::size_t kMaxTopicLength = 255;

            /// Normalize @p topic the way astra_rcl does.
            ///
            /// An in-process-only subscription never reaches astra_rcl, so it has to produce
            /// the same topic string itself: the IntraProcessKey is compared verbatim against
            /// the publisher's normalized name, and a mismatch would silently disconnect the
            /// pair. The rules below are astra_rcl's (src/state.cc, NormalizeTopicName).
            std::string NormalizeTopicOrThrow(const std::string& topic)
            {
                if (topic.empty() || topic == "/")
                {
                    throw RCLError(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                   "create_subscription: the topic name must not be empty");
                }
                if (topic.size() > kMaxTopicLength)
                {
                    throw RCLError(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                   "create_subscription: the topic name is " + std::to_string(topic.size()) +
                                       " bytes, the limit is " + std::to_string(kMaxTopicLength));
                }
                if (topic.back() == '/')
                {
                    throw RCLError(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                   "create_subscription: the topic name '" + topic + "' must not end with '/'");
                }
                if (topic.front() == '/')
                {
                    return topic;
                }
                return "/" + topic;
            }

            /// The two QoS rules astra_rcl validates at init, applied to the in-process path.
            ///
            /// An in-process-only subscription is not seen by astra_rcl, so without this the
            /// same profile would be accepted here and rejected there — a contract that
            /// depends on the entity kind is worse than a duplicated predicate.
            void ValidateQosOrThrow(const astra_rcl_qos_t& qos, const std::string& topic)
            {
                if (qos.history == ASTRA_RCL_QOS_HISTORY_KEEP_LAST && qos.depth == 0)
                {
                    throw RCLError(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                   "create_subscription '" + topic +
                                       "': keep-last history needs a depth of at least 1");
                }
                if (qos.deadline_ns < 0 || qos.lifespan_ns < 0 || qos.liveliness_lease_ns < 0)
                {
                    throw RCLError(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                   "create_subscription '" + topic + "': a QoS duration must not be negative");
                }
            }

        } // namespace

        std::size_t SubscriptionBase::DeriveCapacity(const astra_rcl_qos_t& qos, std::size_t requested)
        {
            if (requested > 0)
            {
                return requested;
            }
            if (qos.history == ASTRA_RCL_QOS_HISTORY_KEEP_ALL)
            {
                return kKeepAllBufferCapacity;
            }
            return std::max<std::size_t>(1, static_cast<std::size_t>(qos.depth));
        }

        SubscriptionBase::SubscriptionBase(std::shared_ptr<detail::NodeImpl> node, const std::string& topic,
                                           const QoS& qos, const SubscriptionOptions& options,
                                           typesupport::TypeSupportPtr type_support) :
            node_(std::move(node)), type_support_(std::move(type_support)), qos_(qos.to_rcl()),
            group_(options.callback_group ? options.callback_group : node_->default_callback_group())
        {
            if (!type_support_)
            {
                throw RCLError(ASTRA_RCL_RET_INVALID_ARGUMENT,
                               "create_subscription '" + topic + "': the message type has no TypeSupportHandle");
            }
            // A subscription is exactly one of the two kinds (§3.4, §5.5):
            //
            //  - transport (default): an astra_rcl subscription, i.e. a DDS reader;
            //  - in-process: NO astra_rcl subscription and NO reader at all, only a mailbox
            //    in the IntraProcessManager.
            //
            // The second kind having no reader is what makes "each receiver gets the sample
            // exactly once" structural instead of a matter of timing: it cannot also take
            // its own process's copy back from DDS.
            const bool in_process_only = options.use_intra_process && IntraProcessManager::enabled();

            const std::unique_lock<std::shared_mutex> lock = node_->lock_exclusive();
            if (!node_->is_valid_locked())
            {
                throw RCLError(ASTRA_RCL_RET_NOT_INITIALIZED,
                               "create_subscription '" + topic + "': node '" + node_->name() + "' is finished");
            }
            if (in_process_only)
            {
                ValidateQosOrThrow(qos_, topic);
                topic_ = NormalizeTopicOrThrow(topic);
            }
            else
            {
                const astra_rcl_message_type_support_t description = detail::MakeTypeSupportVtable(type_support_);
                const astra_rcl_ret_t initialized =
                    astra_rcl_subscription_init(&handle_, node_->handle(), &description, topic.c_str(), &qos_,
                                                DeriveCapacity(qos_, options.buffer_capacity));
                if (initialized != ASTRA_RCL_RET_OK)
                {
                    throw_rcl_error(initialized, "create_subscription '" + topic + "'");
                }
                const char* normalized = astra_rcl_subscription_get_topic_name(&handle_);
                topic_ = (normalized == nullptr) ? topic : std::string(normalized);
            }
            key_.context = node_->context().get();
            key_.topic = topic_;
            key_.type_name = type_support_->type_name();
            key_.schema_hash = type_support_->schema_hash();
            valid_.store(true, std::memory_order_release);

            if (in_process_only)
            {
                const bool keep_all = qos_.history == ASTRA_RCL_QOS_HISTORY_KEEP_ALL;
                intra_process_subscriber_ = std::make_shared<IntraProcessSubscriber>(
                    key_, qos_, static_cast<std::size_t>(qos_.depth), keep_all);
                IntraProcessManager::instance().add_subscriber(intra_process_subscriber_);
            }
        }

        SubscriptionBase::~SubscriptionBase()
        {
            // Unregister before finishing the reader: once the mailbox is gone, no
            // publisher thread can push into it while it is destroyed.
            if (intra_process_subscriber_)
            {
                IntraProcessManager::instance().remove_subscriber(intra_process_subscriber_.get());
            }
            if (handle_.impl != nullptr)
            {
                const std::unique_lock<std::shared_mutex> lock = node_->lock_exclusive();
                static_cast<void>(astra_rcl_subscription_fini(&handle_));
            }
            valid_.store(false, std::memory_order_release);
        }

        astra_rcl_ret_t SubscriptionBase::take_into(void* message, bool* taken)
        {
            *taken = false;
            const std::shared_lock<std::shared_mutex> lock = node_->lock_shared();
            if (!node_->is_valid_locked())
            {
                return ASTRA_RCL_RET_NOT_INITIALIZED;
            }
            const detail::RclCallScope scope(type_support_);
            return astra_rcl_take(&handle_, message, taken);
        }

        void SubscriptionBase::record_take_error(astra_rcl_ret_t code)
        {
            if (code == ASTRA_RCL_RET_NOT_INITIALIZED)
            {
                // The node is gone; that is a lifecycle state, not a broken sample, and the
                // executor must not turn it into a log storm.
                return;
            }
            take_errors_.fetch_add(1, std::memory_order_relaxed);
            if (code == ASTRA_RCL_RET_MESSAGE_TYPE_MISMATCH)
            {
                ALOGW << "astra_rclcpp: subscription " << topic_ << " dropped a sample: " << last_error_message();
                return;
            }
            ALOGE << "astra_rclcpp: subscription " << topic_
                  << " failed to take a sample: " << astra_rcl_ret_to_string(code) << " (" << last_error_message()
                  << ")";
        }

        bool SubscriptionBase::take_intra_process_message(std::shared_ptr<const void>* message)
        {
            if (!intra_process_subscriber_)
            {
                return false;
            }
            return intra_process_subscriber_->take(message);
        }

    } // namespace rclcpp
} // namespace astra
