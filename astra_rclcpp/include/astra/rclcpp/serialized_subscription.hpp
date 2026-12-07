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
#ifndef ASTRA_RCLCPP_SERIALIZED_SUBSCRIPTION_HPP_
#define ASTRA_RCLCPP_SERIALIZED_SUBSCRIPTION_HPP_

/// A reader that does not need the message type at compile time
/// (docs/design/astra_rclcpp.md §3.11).
///
/// Subscription<T> is the typed reader: it deserializes every sample into T and
/// therefore needs T at link time. A diagnostic tool has the opposite requirement - it
/// has to describe a topic it never compiled a message for, and it may only know the
/// type identity from the discovery graph. This class is that reader: it hands over the
/// envelope (type identity, sequence number, producer timestamp) together with the
/// payload bytes, and leaves decoding to the caller.
///
/// Contract:
///  - The subscription is a real DDS reader created through the node's context, so it
///    uses the one participant of the process (no second participant, no polluted graph
///    query). It matches writers by the type identity passed to the factory.
///  - The rcl type guard applies unchanged: a sample whose type identity differs from
///    the one asked for is dropped and never returned, so a caller can never decode
///    foreign bytes into its own message type.
///  - take() does not block and does not deserialize; a polling caller (a CLI) drives
///    it, which is why this class is not an Executor entity and has no callback.
///  - Decoding is the caller's step: the type registry of the installed prefix
///    (docs/09-type-registry.md) names the type, and the decoder of astra_rclpy (see
///    astra_tools' `topic echo`) turns the payload into a value of the generated IDL
///    type.

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "astra/rcl/sample.hpp"
#include "astra/rcl/subscription.hpp"
#include "astra/rclcpp/detail/node_impl.hpp"
#include "astra/rclcpp/qos.hpp"

namespace astra
{
    namespace rclcpp
    {

        /// One sample as the transport delivered it.
        struct SerializedSample
        {
            /// Business type of the sample, exactly as the producer stamped it.
            std::string type_name;
            /// Schema hash of that type.
            std::string schema_hash;
            /// Producer sequence number; 0 when the producer left it unset.
            std::int64_t sequence_number{0};
            /// Producer publish time, seconds part of the Unix epoch.
            std::int64_t stamp_sec{0};
            /// Producer publish time, nanoseconds part.
            std::uint32_t stamp_nanosec{0};
            /// Payload bytes (the message encoding; empty for an empty message).
            std::vector<std::uint8_t> payload;
        };

        /// A type erased reader on one topic (§3.11).
        ///
        /// Creation goes through Node::create_serialized_subscription(); the object
        /// throws RCLError when the node is finished, the topic is malformed, the QoS is
        /// invalid or the type identity is unusable (an empty type name or a schema hash
        /// that is not 32 lowercase hexadecimal characters - the identity of a topic whose
        /// endpoint published none cannot be subscribed to, and saying so is better than
        /// matching nothing forever).
        ///
        /// Lifetime: the object holds the node state, so the rcl node outlives it; the
        /// rcl node finishes the reader itself when it is destroyed, after which take()
        /// throws ASTRA_RCL_RET_NOT_INITIALIZED. Destruction is idempotent with that.
        class SerializedSubscription
        {
        public:
            using SharedPtr = std::shared_ptr<SerializedSubscription>;

            ~SerializedSubscription();

            SerializedSubscription(const SerializedSubscription&) = delete;
            SerializedSubscription& operator=(const SerializedSubscription&) = delete;

            /// The topic name normalized to a leading '/' (as astra_rcl stores it).
            const std::string& topic_name() const noexcept { return topic_; }
            /// The type name this reader accepts.
            const std::string& type_name() const noexcept { return type_name_; }
            /// The schema hash this reader accepts.
            const std::string& schema_hash() const noexcept { return schema_hash_; }

            /// True while the reader exists. False once the node or its context is gone.
            bool is_valid() const noexcept { return valid_.load(std::memory_order_acquire); }

            /// Take the oldest buffered sample into @p sample, without blocking.
            ///
            /// Returns true when a sample was copied and false when the queue was empty.
            /// @p sample is overwritten only when true is returned.
            ///
            /// Throws RCLError when the reader is gone (ASTRA_RCL_RET_NOT_INITIALIZED) or
            /// the backend refused the take; a sample dropped by the type guard is counted
            /// as "empty" for the caller (the backend already refused the identity, so a
            /// mismatch here is a race with a re-created writer, not a caller mistake).
            bool take(SerializedSample* sample);

        private:
            friend class Node;

            SerializedSubscription(const std::shared_ptr<detail::NodeImpl>& node, const std::string& topic,
                                   const std::string& type_name, const std::string& schema_hash, const QoS& qos,
                                   std::size_t capacity);

            std::shared_ptr<detail::NodeImpl> node_;
            astra_rcl_subscription_t handle_{};
            std::string topic_;
            std::string type_name_;
            std::string schema_hash_;
            std::atomic<bool> valid_{false};
        };

    } // namespace rclcpp
} // namespace astra

#endif // ASTRA_RCLCPP_SERIALIZED_SUBSCRIPTION_HPP_
