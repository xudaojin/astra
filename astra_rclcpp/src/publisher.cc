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
#include "astra/rclcpp/publisher.hpp"

#include <shared_mutex>
#include <string>
#include <utility>

#include "astra/logging/alog.hpp"
#include "astra/rcl/errors.hpp"

namespace astra
{
    namespace rclcpp
    {

        PublisherBase::PublisherBase(std::shared_ptr<detail::NodeImpl> node, const std::string& topic, const QoS& qos,
                                     typesupport::TypeSupportPtr type_support, IntraProcessPolicy policy) :
            node_(std::move(node)), type_support_(std::move(type_support)), qos_(qos.to_rcl()), policy_(policy)
        {
            if (!type_support_)
            {
                throw RCLError(ASTRA_RCL_RET_INVALID_ARGUMENT,
                               "create_publisher '" + topic + "': the message type has no TypeSupportHandle");
            }
            // The exclusive lock is what makes "create a publisher while the node is torn
            // down" well defined: either the creator sees a live node or it throws.
            const std::unique_lock<std::shared_mutex> lock = node_->lock_exclusive();
            if (!node_->is_valid_locked())
            {
                throw RCLError(ASTRA_RCL_RET_NOT_INITIALIZED,
                               "create_publisher '" + topic + "': node '" + node_->name() + "' is finished");
            }
            const astra_rcl_message_type_support_t description = detail::MakeTypeSupportVtable(type_support_);
            const astra_rcl_ret_t initialized =
                astra_rcl_publisher_init(&handle_, node_->handle(), &description, topic.c_str(), &qos_);
            if (initialized != ASTRA_RCL_RET_OK)
            {
                throw_rcl_error(initialized, "create_publisher '" + topic + "'");
            }
            const char* normalized = astra_rcl_publisher_get_topic_name(&handle_);
            topic_ = (normalized == nullptr) ? topic : std::string(normalized);
            key_.context = node_->context().get();
            key_.topic = topic_;
            key_.type_name = type_support_->type_name();
            key_.schema_hash = type_support_->schema_hash();
            valid_.store(true, std::memory_order_release);
        }

        PublisherBase::~PublisherBase()
        {
            if (handle_.impl != nullptr)
            {
                // The exclusive lock waits for every publish() in flight and keeps the rcl
                // node alive across the fini.
                const std::unique_lock<std::shared_mutex> lock = node_->lock_exclusive();
                static_cast<void>(astra_rcl_publisher_fini(&handle_));
            }
            valid_.store(false, std::memory_order_release);
        }

        std::size_t PublisherBase::matched_subscriptions() const
        {
            if (!node_)
            {
                return 0;
            }
            // The shared lock keeps the handle from being finished under the query; the
            // rcl getter itself never blocks (it is a plain read of the middleware count).
            const std::shared_lock<std::shared_mutex> lock = node_->lock_shared();
            if (!node_->is_valid_locked() || handle_.impl == nullptr)
            {
                return 0;
            }
            return astra_rcl_publisher_get_matched_subscriptions(&handle_);
        }

        void PublisherBase::require_usable() const
        {
            const std::shared_lock<std::shared_mutex> lock = node_->lock_shared();
            if (!node_->is_valid_locked())
            {
                throw RCLError(ASTRA_RCL_RET_NOT_INITIALIZED,
                               "publish '" + topic_ + "': node '" + node_->name() + "' is finished");
            }
        }

        bool PublisherBase::transport_needed() const
        {
            if (policy_ != IntraProcessPolicy::kDefault)
            {
                return false;
            }
            // transient-local has to be written even with nothing matched: a late joiner is
            // exactly what that durability is for (§5.5).
            if (qos_.durability == ASTRA_RCL_QOS_DURABILITY_TRANSIENT_LOCAL)
            {
                return true;
            }
            return matched_subscriptions() > 0;
        }

        void PublisherBase::publish_raw(const void* message)
        {
            const std::shared_lock<std::shared_mutex> lock = node_->lock_shared();
            if (!node_->is_valid_locked())
            {
                throw RCLError(ASTRA_RCL_RET_NOT_INITIALIZED,
                               "publish '" + topic_ + "': node '" + node_->name() + "' is finished");
            }
            // The vtable astra_rcl calls back into reads this scope, so serialization goes
            // through this publisher's own TypeSupportHandle and not through a process-wide one.
            const detail::RclCallScope scope(type_support_);
            const astra_rcl_ret_t published = astra_rcl_publish(&handle_, message);
            if (published != ASTRA_RCL_RET_OK)
            {
                throw_rcl_error(published, "publish '" + topic_ + "'");
            }
        }

    } // namespace rclcpp
} // namespace astra
