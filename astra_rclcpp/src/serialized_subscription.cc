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
 * @date    2026-12-05
 *****************************************************************************/
#include "astra/rclcpp/serialized_subscription.hpp"

#include <algorithm>
#include <cstddef>
#include <shared_mutex>
#include <string>
#include <utility>

#include "astra/rcl/errors.hpp"
#include "astra/rclcpp/exceptions.hpp"
#include "astra/typesupport/type_support.hpp"

namespace astra
{
    namespace rclcpp
    {
        namespace
        {

            /// The hooks a serialized reader never reaches.
            ///
            /// astra_rcl_subscription_init() requires a complete message type description,
            /// and it is right to: a reader that deserializes needs both hooks. This reader
            /// takes bytes (astra_rcl_take_serialized()), so neither hook is ever called, and
            /// one that refuses loudly is the honest placeholder - a future code path that
            /// did reach it fails instead of silently accepting a sample nobody decoded.
            bool RejectSerialize(const void* message, astra_rcl_serialized_message_t* out,
                                 const astra_rcl_allocator_t* allocator)
            {
                static_cast<void>(message);
                static_cast<void>(out);
                static_cast<void>(allocator);
                return false;
            }

            bool RejectDeserialize(const astra_rcl_serialized_message_t* in, void* message)
            {
                static_cast<void>(in);
                static_cast<void>(message);
                return false;
            }

            /// The capacity a serialized reader buffers per writer, derived like the typed
            /// reader does (SubscriptionBase::DeriveCapacity).
            std::size_t DeriveCapacity(const astra_rcl_qos_t& qos, std::size_t requested)
            {
                if (requested > 0)
                {
                    return requested;
                }
                if (qos.history == ASTRA_RCL_QOS_HISTORY_KEEP_ALL)
                {
                    return 1024;
                }
                return std::max<std::size_t>(1, static_cast<std::size_t>(qos.depth));
            }

        } // namespace

        SerializedSubscription::SerializedSubscription(const std::shared_ptr<detail::NodeImpl>& node,
                                                       const std::string& topic, const std::string& type_name,
                                                       const std::string& schema_hash, const QoS& qos,
                                                       std::size_t capacity) :
            node_(node), topic_(topic), type_name_(type_name), schema_hash_(schema_hash)
        {
            if (type_name_.empty())
            {
                throw RCLError(ASTRA_RCL_RET_INVALID_ARGUMENT,
                               "create_serialized_subscription '" + topic +
                                   "': the type name is empty; a reader needs the business type identity of the "
                                   "topic (astra topic list reports it)");
            }
            if (!typesupport::is_valid_schema_hash(schema_hash_.c_str()))
            {
                throw RCLError(ASTRA_RCL_RET_INVALID_ARGUMENT,
                               "create_serialized_subscription '" + topic + "': '" + schema_hash_ +
                                   "' is not a schema hash (32 lowercase hexadecimal characters); an endpoint that "
                                   "published no type identity cannot be subscribed to");
            }
            const astra_rcl_qos_t rcl_qos = qos.to_rcl();
            astra_rcl_message_type_support_t description{};
            description.type_name = type_name_.c_str();
            description.schema_hash = schema_hash_.c_str();
            description.serialize = &RejectSerialize;
            description.deserialize = &RejectDeserialize;
            description.create_message = nullptr;
            description.destroy_message = nullptr;
            description.impl = nullptr;

            const std::unique_lock<std::shared_mutex> lock = node_->lock_exclusive();
            if (!node_->is_valid_locked())
            {
                throw RCLError(ASTRA_RCL_RET_NOT_INITIALIZED,
                               "create_serialized_subscription '" + topic + "': node '" + node_->name() +
                                   "' is finished");
            }
            const astra_rcl_ret_t initialized =
                astra_rcl_subscription_init(&handle_, node_->handle(), &description, topic.c_str(), &rcl_qos,
                                            DeriveCapacity(rcl_qos, capacity));
            if (initialized != ASTRA_RCL_RET_OK)
            {
                throw_rcl_error(initialized, "create_serialized_subscription '" + topic + "'");
            }
            const char* normalized = astra_rcl_subscription_get_topic_name(&handle_);
            if (normalized != nullptr)
            {
                topic_ = normalized;
            }
            valid_.store(true, std::memory_order_release);
        }

        SerializedSubscription::~SerializedSubscription()
        {
            if (handle_.impl != nullptr)
            {
                const std::unique_lock<std::shared_mutex> lock = node_->lock_exclusive();
                static_cast<void>(astra_rcl_subscription_fini(&handle_));
            }
            valid_.store(false, std::memory_order_release);
        }

        bool SerializedSubscription::take(SerializedSample* sample)
        {
            if (sample == nullptr)
            {
                throw RCLError(ASTRA_RCL_RET_INVALID_ARGUMENT, "take: sample is null");
            }
            astra_rcl_sample_t raw{};
            static_cast<void>(astra_rcl_sample_init(&raw, nullptr));

            bool taken = false;
            astra_rcl_ret_t code = ASTRA_RCL_RET_OK;
            {
                const std::shared_lock<std::shared_mutex> lock = node_->lock_shared();
                if (!node_->is_valid_locked())
                {
                    code = ASTRA_RCL_RET_NOT_INITIALIZED;
                }
                else
                {
                    code = astra_rcl_take_serialized(&handle_, &raw, &taken);
                }
            }
            if (code == ASTRA_RCL_RET_MESSAGE_TYPE_MISMATCH)
            {
                // The identifier of the writer changed between the graph query and this
                // sample; for a polling caller the queue was simply empty this round.
                taken = false;
            }
            else if (code != ASTRA_RCL_RET_OK)
            {
                const std::string detail = last_error_message();
                static_cast<void>(astra_rcl_sample_fini(&raw));
                throw RCLError(code, "take '" + topic_ + "': " + detail);
            }
            if (!taken)
            {
                static_cast<void>(astra_rcl_sample_fini(&raw));
                return false;
            }

            sample->type_name = (raw.type_name == nullptr) ? std::string() : std::string(raw.type_name);
            sample->schema_hash = (raw.schema_hash == nullptr) ? std::string() : std::string(raw.schema_hash);
            sample->sequence_number = raw.sequence_number;
            sample->stamp_sec = raw.stamp_sec;
            sample->stamp_nanosec = raw.stamp_nanosec;
            sample->payload.clear();
            if (raw.payload.size > 0 && raw.payload.buffer != nullptr)
            {
                sample->payload.assign(raw.payload.buffer, raw.payload.buffer + raw.payload.size);
            }
            static_cast<void>(astra_rcl_sample_fini(&raw));
            return true;
        }

    } // namespace rclcpp
} // namespace astra
