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
#include <cstring>
#include <memory>
#include <string>
#include <utility>

#include "astra/rcutils/allocator.hpp"

namespace astra
{
    namespace rcl
    {
        namespace
        {
            /// Copy @p value into an owned C string, or return null when the allocator fails.
            char* CopySerializedString(const std::string& value, const astra_rcutils_allocator_t& allocator)
            {
                auto* copy = static_cast<char*>(astra_rcutils_allocate(value.size() + 1, &allocator));
                if (copy == nullptr)
                {
                    return nullptr;
                }
                std::memcpy(copy, value.c_str(), value.size() + 1);
                return copy;
            }

            /// Release what an earlier take put into @p sample, keeping the struct usable and its
            /// allocator unchanged.
            void ReleaseSerializedPayload(astra_rcl_sample_t* sample, const astra_rcutils_allocator_t& allocator)
            {
                astra_rcutils_deallocate(sample->type_name, &allocator);
                astra_rcutils_deallocate(sample->schema_hash, &allocator);
                astra_rcutils_deallocate(sample->payload.buffer, &allocator);
                sample->type_name = nullptr;
                sample->schema_hash = nullptr;
                sample->payload.buffer = nullptr;
                sample->payload.size = 0;
                sample->payload.capacity = 0;
                sample->sequence_number = 0;
                sample->stamp_sec = 0;
                sample->stamp_nanosec = 0;
            }

        } // namespace

        SubscriptionState::SubscriptionState(NodeState* node, std::unique_ptr<rmw::Subscription> subscription,
                                             std::string topic, TypeSpec type_spec, rmw::Qos qos) :
            node_(node), subscription_(std::move(subscription)), topic_(std::move(topic)),
            type_spec_(std::move(type_spec)), qos_(qos)
        {
            node_->Retain();
        }

        SubscriptionState::~SubscriptionState()
        {
            static_cast<void>(Close());
            node_->Release();
        }

        astra_rcl_ret_t SubscriptionState::Close()
        {
            std::unique_ptr<rmw::Subscription> subscription;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                subscription = std::move(subscription_);
            }
            if (subscription != nullptr)
            {
                node_->RemoveChild(this);
            }
            // The reader deregisters itself from every wait set that holds it, so a wait
            // set that outlives this subscription keeps working (astra_rmw wait_set.hpp).
            subscription.reset();
            return ASTRA_RCL_RET_OK;
        }

        rmw::Subscription* SubscriptionState::rmw_subscription() const noexcept
        {
            std::lock_guard<std::mutex> lock(mutex_);
            return subscription_.get();
        }

        rmw::Participant* SubscriptionState::participant() noexcept { return node_->participant(); }

        astra_rcl_ret_t SubscriptionState::TakeEnvelope(rmw::SerializedMessage* incoming, bool* taken)
        {
            {
                std::lock_guard<std::mutex> lock(mutex_);
                if (subscription_ == nullptr)
                {
                    return SetErrorf(ASTRA_RCL_RET_NOT_INITIALIZED, "take: the subscription is finished (topic '%s')",
                                     topic_.c_str());
                }
                bool has_more = false;
                const rmw::Result result = subscription_->Take(incoming, taken, &has_more);
                if (!result)
                {
                    *taken = false;
                    return FromRmwResult(result, "take");
                }
            }
            if (!*taken)
            {
                return ASTRA_RCL_RET_OK;
            }

            // The rcl half of the type guard (docs/02-wire-protocol.md §3): bytes of another
            // type identity are dropped here and never reach the deserializer, whatever the
            // backend did.
            if (incoming->type_name != type_spec_.type_name || incoming->schema_hash != type_spec_.schema_hash)
            {
                // The sample was already consumed from the backend queue: it is dropped, and the
                // caller must not believe it received anything.
                *taken = false;
                return SetErrorf(ASTRA_RCL_RET_MESSAGE_TYPE_MISMATCH,
                                 "take: dropped a sample of type '%s' (schema '%s') on topic '%s'; this "
                                 "subscription expects '%s' (schema '%s')",
                                 incoming->type_name.c_str(), incoming->schema_hash.c_str(), topic_.c_str(),
                                 type_spec_.type_name.c_str(), type_spec_.schema_hash.c_str());
            }
            return ASTRA_RCL_RET_OK;
        }

        astra_rcl_ret_t SubscriptionState::Take(void* message, bool* taken)
        {
            if (message == nullptr || taken == nullptr)
            {
                if (taken != nullptr)
                {
                    *taken = false;
                }
                return SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "take: message and taken must not be null");
            }
            *taken = false;

            rmw::SerializedMessage incoming;
            const astra_rcl_ret_t status = TakeEnvelope(&incoming, taken);
            if (status != ASTRA_RCL_RET_OK || !*taken)
            {
                return status;
            }

            astra_rcl_serialized_message_t view{};
            view.buffer = incoming.payload.empty() ? nullptr : incoming.payload.data();
            view.size = incoming.payload.size();
            view.capacity = view.size;
            // The allocator field is meaningless for a deserialization view (see
            // type_support.hpp); the buffer belongs to the backend and is not released here.
            if (!type_spec_.vtable.deserialize(&view, message))
            {
                *taken = false;
                return SetErrorf(ASTRA_RCL_RET_DESERIALIZE_FAILED,
                                 "take: the bytes of a sample of type '%s' on topic '%s' are not a valid "
                                 "encoding of that type",
                                 type_spec_.type_name.c_str(), topic_.c_str());
            }
            return ASTRA_RCL_RET_OK;
        }

        astra_rcl_ret_t SubscriptionState::TakeSerialized(astra_rcl_sample_t* sample, bool* taken)
        {
            if (sample == nullptr || taken == nullptr)
            {
                if (taken != nullptr)
                {
                    *taken = false;
                }
                return SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "take_serialized: sample and taken must not be null");
            }
            *taken = false;

            // The allocator of the sample is the one the caller passed to
            // astra_rcl_sample_init(); a zero-initialized struct means the process default.
            astra_rcutils_allocator_t allocator = ToRcutilsAllocator(sample->payload.allocator);
            if (sample->payload.allocator.allocate == nullptr || !astra_rcl_allocator_is_valid(&sample->payload.allocator))
            {
                allocator = astra_rcutils_get_default_allocator();
                sample->payload.allocator = ToRclAllocator(allocator);
            }
            // A sample that is already filled is released first: the bytes of an earlier call
            // must never be reported as the payload of this one.
            ReleaseSerializedPayload(sample, allocator);

            rmw::SerializedMessage incoming;
            const astra_rcl_ret_t status = TakeEnvelope(&incoming, taken);
            if (status != ASTRA_RCL_RET_OK || !*taken)
            {
                return status;
            }

            sample->type_name = CopySerializedString(incoming.type_name, allocator);
            if (sample->type_name == nullptr)
            {
                return SetErrorf(ASTRA_RCL_RET_BAD_ALLOC, "take_serialized: out of memory (type_name)");
            }
            sample->schema_hash = CopySerializedString(incoming.schema_hash, allocator);
            if (sample->schema_hash == nullptr)
            {
                return SetErrorf(ASTRA_RCL_RET_BAD_ALLOC, "take_serialized: out of memory (schema_hash)");
            }
            sample->sequence_number = incoming.sequence_number;
            sample->stamp_sec = incoming.stamp_sec;
            sample->stamp_nanosec = incoming.stamp_nanosec;
            if (!incoming.payload.empty())
            {
                auto* buffer = static_cast<uint8_t*>(astra_rcutils_allocate(incoming.payload.size(), &allocator));
                if (buffer == nullptr)
                {
                    *taken = false;
                    return SetErrorf(ASTRA_RCL_RET_BAD_ALLOC, "take_serialized: out of memory (%zu payload bytes)",
                                     incoming.payload.size());
                }
                std::memcpy(buffer, incoming.payload.data(), incoming.payload.size());
                sample->payload.buffer = buffer;
                sample->payload.size = incoming.payload.size();
                sample->payload.capacity = incoming.payload.size();
            }
            return ASTRA_RCL_RET_OK;
        }

    } // namespace rcl
} // namespace astra

extern "C" {

astra_rcl_ret_t astra_rcl_subscription_init(astra_rcl_subscription_t* subscription, const astra_rcl_node_t* node,
                                            const astra_rcl_message_type_support_t* type_support,
                                            const char* topic_name, const astra_rcl_qos_t* qos, size_t capacity)
{
    return astra::rcl::Guarded(
        "subscription_init",
        [&]() -> astra_rcl_ret_t
        {
            if (subscription == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "subscription_init: subscription is null");
            }
            if (subscription->impl != nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_ALREADY_INITIALIZED,
                                             "subscription_init: the subscription is already initialized");
            }
            if (node == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "subscription_init: node is null");
            }
            auto* node_state = astra::rcl::StateOf<astra::rcl::NodeState>(node->impl);
            if (node_state == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_NOT_INITIALIZED,
                                             "subscription_init: the node is not initialized");
            }
            astra::rmw::Participant* participant = node_state->participant();
            if (participant == nullptr)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_NOT_INITIALIZED,
                                             "subscription_init: the node or its context is finished");
            }
            if (capacity == 0)
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                             "subscription_init: capacity must be at least 1");
            }
            astra::rcl::TypeSpec type_spec;
            astra_rcl_ret_t status = astra::rcl::CaptureTypeSupport(type_support, "subscription_init", &type_spec);
            if (status != ASTRA_RCL_RET_OK)
            {
                return status;
            }
            std::string topic;
            status = astra::rcl::NormalizeTopicName(topic_name, "subscription_init", &topic);
            if (status != ASTRA_RCL_RET_OK)
            {
                return status;
            }
            astra::rmw::Qos qos_value;
            status = astra::rcl::ToRmwQos(qos, "subscription_init", &qos_value);
            if (status != ASTRA_RCL_RET_OK)
            {
                return status;
            }

            std::unique_ptr<astra::rmw::Subscription> rmw_subscription;
            const astra::rmw::Result created = participant->CreateSubscription(
                topic, type_spec.type_name, type_spec.schema_hash, qos_value, capacity, &rmw_subscription);
            if (!created)
            {
                return astra::rcl::FromRmwResult(created, "subscription_init");
            }
            auto state = std::make_unique<astra::rcl::SubscriptionState>(
                node_state, std::move(rmw_subscription), std::move(topic), std::move(type_spec), qos_value);
            if (!node_state->AddChild(state.get()))
            {
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_NOT_INITIALIZED,
                                             "subscription_init: the node was finished during the call");
            }
            subscription->impl = state.release();
            return ASTRA_RCL_RET_OK;
        });
}

astra_rcl_ret_t astra_rcl_take(astra_rcl_subscription_t* subscription, void* message, bool* taken)
{
    return astra::rcl::Guarded(
        "take",
        [&]() -> astra_rcl_ret_t
        {
            if (subscription == nullptr)
            {
                if (taken != nullptr)
                {
                    *taken = false;
                }
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "take: subscription is null");
            }
            auto* state = astra::rcl::StateOf<astra::rcl::SubscriptionState>(subscription->impl);
            if (state == nullptr)
            {
                if (taken != nullptr)
                {
                    *taken = false;
                }
                return astra::rcl::SetErrorf(ASTRA_RCL_RET_NOT_INITIALIZED,
                                             "take: the subscription is not initialized or already finished");
            }
            return state->Take(message, taken);
        });
}

astra_rcl_ret_t astra_rcl_subscription_fini(astra_rcl_subscription_t* subscription)
{
    return astra::rcl::Guarded("subscription_fini",
                               [&]() -> astra_rcl_ret_t
                               {
                                   if (subscription == nullptr)
                                   {
                                       return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                                                    "subscription_fini: subscription is null");
                                   }
                                   auto* state = astra::rcl::StateOf<astra::rcl::SubscriptionState>(subscription->impl);
                                   if (state == nullptr)
                                   {
                                       return ASTRA_RCL_RET_OK;
                                   }
                                   subscription->impl = nullptr;
                                   static_cast<void>(state->Close());
                                   state->Release();
                                   return ASTRA_RCL_RET_OK;
                               });
}

const char* astra_rcl_subscription_get_topic_name(const astra_rcl_subscription_t* subscription)
{
    return astra::rcl::GuardedString("subscription_get_topic_name",
                                     [&]() -> const char*
                                     {
                                         auto* state = subscription == nullptr
                                             ? nullptr
                                             : astra::rcl::StateOf<astra::rcl::SubscriptionState>(subscription->impl);
                                         return state == nullptr ? nullptr : state->topic_name();
                                     });
}

} // extern "C"