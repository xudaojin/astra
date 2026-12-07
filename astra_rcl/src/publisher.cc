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
#include "astra/rcl/detail/state.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "astra/rcutils/time.hpp"

namespace astra
{
    namespace rcl
    {
        namespace
        {

            /// Release the serialized buffer on every exit path, including an exception
            /// thrown by the rmw layer after serialize() succeeded.
            class SerializedBufferGuard
            {
            public:
                explicit SerializedBufferGuard(astra_rcl_serialized_message_t* message) : message_(message) {}
                ~SerializedBufferGuard() { static_cast<void>(astra_rcl_serialized_message_fini(message_)); }

                SerializedBufferGuard(const SerializedBufferGuard&) = delete;
                SerializedBufferGuard& operator=(const SerializedBufferGuard&) = delete;

            private:
                astra_rcl_serialized_message_t* message_;
            };

        } // namespace

        PublisherState::PublisherState(NodeState* node, std::unique_ptr<rmw::Publisher> publisher, std::string topic,
                                       TypeSpec type_spec, rmw::Qos qos) :
            node_(node), publisher_(std::move(publisher)), topic_(std::move(topic)), type_spec_(std::move(type_spec)),
            qos_(qos)
        {
            node_->Retain();
        }

        PublisherState::~PublisherState()
        {
            static_cast<void>(Close());
            node_->Release();
        }

        astra_rcl_ret_t PublisherState::Close()
        {
            std::unique_ptr<rmw::Publisher> publisher;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                publisher = std::move(publisher_);
            }
            if (publisher != nullptr)
            {
                // The node lock is taken through RemoveChild() after this publisher's lock was
                // released, so the publisher -> node order has no cycle with node -> children.
                node_->RemoveChild(this);
            }
            publisher.reset();
            return ASTRA_RCL_RET_OK;
        }

        astra_rcl_ret_t PublisherState::Publish(const void* message)
        {
            if (message == nullptr)
            {
                return SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "publish: message is null");
            }
            std::lock_guard<std::mutex> lock(mutex_);
            if (publisher_ == nullptr)
            {
                return SetErrorf(ASTRA_RCL_RET_NOT_INITIALIZED, "publish: the publisher is finished (topic '%s')",
                                 topic_.c_str());
            }

            astra_rcl_serialized_message_t serialized{};
            serialized.allocator = ToRclAllocator(astra_rcutils_get_default_allocator());
            SerializedBufferGuard buffer_guard(&serialized);

            if (type_spec_.vtable.serialize == nullptr ||
                !type_spec_.vtable.serialize(message, &serialized, &serialized.allocator))
            {
                return SetErrorf(ASTRA_RCL_RET_SERIALIZE_FAILED,
                                 "publish: the type support could not serialize the message of type '%s' on "
                                 "topic '%s'",
                                 type_spec_.type_name.c_str(), topic_.c_str());
            }
            if (serialized.size > 0 && serialized.buffer == nullptr)
            {
                return SetErrorf(ASTRA_RCL_RET_SERIALIZE_FAILED,
                                 "publish: the type support reported %zu bytes with a null buffer", serialized.size);
            }
            return Deliver(serialized.buffer, serialized.size, "publish");
        }

        astra_rcl_ret_t PublisherState::PublishSerialized(const void* bytes, std::size_t size)
        {
            if (bytes == nullptr && size > 0)
            {
                return SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                 "publish_serialized: %zu bytes were passed with a null buffer", size);
            }
            std::lock_guard<std::mutex> lock(mutex_);
            if (publisher_ == nullptr)
            {
                return SetErrorf(ASTRA_RCL_RET_NOT_INITIALIZED,
                                 "publish_serialized: the publisher is finished (topic '%s')", topic_.c_str());
            }
            return Deliver(static_cast<const std::uint8_t*>(bytes), size, "publish_serialized");
        }

        astra_rcl_ret_t PublisherState::Deliver(const std::uint8_t* bytes, std::size_t size, const char* where)
        {
            rmw::SerializedMessage outgoing;
            outgoing.type_name = type_spec_.type_name;
            outgoing.schema_hash = type_spec_.schema_hash;
            if (size > 0)
            {
                outgoing.payload.assign(bytes, bytes + size);
            }
            outgoing.sequence_number = ++sequence_;

            astra_rcutils_time_point_value_t now = 0;
            if (astra_rcutils_system_time_now(&now) == ASTRA_RCUTILS_RET_OK)
            {
                outgoing.stamp_sec = now / 1000000000;
                outgoing.stamp_nanosec = static_cast<std::uint32_t>(now % 1000000000);
            }

            const rmw::Result published = publisher_->Publish(outgoing);
            if (!published)
            {
                return FromRmwResult(published, where);
            }
            return ASTRA_RCL_RET_OK;
        }

        std::size_t PublisherState::matched_subscriptions() const
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (publisher_ == nullptr)
            {
                return 0;
            }
            // Direct pass-through: the backend is the only source of truth for matching, and
            // a same-process direct delivery never creates a middleware subscription, so it is
            // deliberately not counted here (docs/design/astra_rcl.md §3.6).
            return publisher_->MatchedSubscriptions();
        }

    } // namespace rcl
} // namespace astra

extern "C" {

astra_rcl_ret_t astra_rcl_publisher_init(astra_rcl_publisher_t* publisher, const astra_rcl_node_t* node,
                                         const astra_rcl_message_type_support_t* type_support, const char* topic_name,
                                         const astra_rcl_qos_t* qos)
{
    return astra::rcl::Guarded(
        "publisher_init",
        [&]() -> astra_rcl_ret_t
        {
            if (publisher == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "publisher_init: publisher is null");
            }
            if (publisher->impl != nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_ALREADY_INITIALIZED,
                                             "publisher_init: the publisher is already initialized");
            }
            if (node == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "publisher_init: node is null");
            }
            auto* node_state = astra::rcl::StateOf<astra::rcl::NodeState>(node->impl);
            if (node_state == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_NOT_INITIALIZED,
                                             "publisher_init: the node is not initialized");
            }
            astra::rmw::Participant* participant = node_state->participant();
            if (participant == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_NOT_INITIALIZED,
                                             "publisher_init: the node or its context is finished");
            }
            astra::rcl::TypeSpec type_spec;
            astra_rcl_ret_t status = astra::rcl::CaptureTypeSupport(type_support, "publisher_init", &type_spec);
            if (status != ASTRA_RCL_RET_OK)
            {
                return status;
            }
            std::string topic;
            status = astra::rcl::NormalizeTopicName(topic_name, "publisher_init", &topic);
            if (status != ASTRA_RCL_RET_OK)
            {
                return status;
            }
            astra::rmw::Qos qos_value;
            status = astra::rcl::ToRmwQos(qos, "publisher_init", &qos_value);
            if (status != ASTRA_RCL_RET_OK)
            {
                return status;
            }

            std::unique_ptr<astra::rmw::Publisher> rmw_publisher;
            const astra::rmw::Result created = participant->CreatePublisher(
                topic, type_spec.type_name, type_spec.schema_hash, qos_value, &rmw_publisher);
            if (!created)
            {
                return astra::rcl::FromRmwResult(created, "publisher_init");
            }
            auto state = std::make_unique<astra::rcl::PublisherState>(
                node_state, std::move(rmw_publisher), std::move(topic), std::move(type_spec), qos_value);
            if (!node_state->AddChild(state.get()))
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_NOT_INITIALIZED,
                                             "publisher_init: the node was finished during the call");
            }
            publisher->impl = state.release();
            return ASTRA_RCL_RET_OK;
        });
}

astra_rcl_ret_t astra_rcl_publish(astra_rcl_publisher_t* publisher, const void* message)
{
    return astra::rcl::Guarded(
        "publish",
        [&]() -> astra_rcl_ret_t
        {
            if (publisher == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "publish: publisher is null");
            }
            auto* state = astra::rcl::StateOf<astra::rcl::PublisherState>(publisher->impl);
            if (state == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_NOT_INITIALIZED,
                                             "publish: the publisher is not initialized or already finished");
            }
            return state->Publish(message);
        });
}

astra_rcl_ret_t astra_rcl_publish_serialized(astra_rcl_publisher_t* publisher, const void* bytes, size_t size)
{
    return astra::rcl::Guarded(
        "publish_serialized",
        [&]() -> astra_rcl_ret_t
        {
            if (publisher == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "publish_serialized: publisher is null");
            }
            auto* state = astra::rcl::StateOf<astra::rcl::PublisherState>(publisher->impl);
            if (state == nullptr)
            {
                return astra::rcl::SetErrorf(
                    ASTRA_RCL_RET_NOT_INITIALIZED,
                    "publish_serialized: the publisher is not initialized or already finished");
            }
            return state->PublishSerialized(bytes, size);
        });
}

astra_rcl_ret_t astra_rcl_publisher_fini(astra_rcl_publisher_t* publisher)
{
    return astra::rcl::Guarded("publisher_fini",
                               [&]() -> astra_rcl_ret_t
                               {
                                   if (publisher == nullptr)
                                   {
                                       return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                                                    "publisher_fini: publisher is null");
                                   }
                                   auto* state = astra::rcl::StateOf<astra::rcl::PublisherState>(publisher->impl);
                                   if (state == nullptr)
                                   {
                                       return ASTRA_RCL_RET_OK;
                                   }
                                   publisher->impl = nullptr;
                                   static_cast<void>(state->Close());
                                   state->Release();
                                   return ASTRA_RCL_RET_OK;
                               });
}

size_t astra_rcl_publisher_get_matched_subscriptions(const astra_rcl_publisher_t* publisher)
{
    return astra::rcl::GuardedValue<std::size_t>(
        "publisher_get_matched_subscriptions", 0,
        [&]() -> std::size_t
        {
            if (publisher == nullptr)
            {
                static_cast<void>(astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                                        "publisher_get_matched_subscriptions: publisher "
                                                        "is null"));
                return 0;
            }
            auto* state = astra::rcl::StateOf<astra::rcl::PublisherState>(publisher->impl);
            if (state == nullptr)
            {
                static_cast<void>(astra::rcl::SetErrorf(
                    ASTRA_RCL_RET_NOT_INITIALIZED,
                    "publisher_get_matched_subscriptions: the publisher is not initialized or already "
                    "finished"));
                return 0;
            }
            return state->matched_subscriptions();
        });
}

const char* astra_rcl_publisher_get_topic_name(const astra_rcl_publisher_t* publisher)
{
    return astra::rcl::GuardedString("publisher_get_topic_name",
                                     [&]() -> const char*
                                     {
                                         auto* state = publisher == nullptr
                                             ? nullptr
                                             : astra::rcl::StateOf<astra::rcl::PublisherState>(publisher->impl);
                                         return state == nullptr ? nullptr : state->topic_name();
                                     });
}

} // extern "C"