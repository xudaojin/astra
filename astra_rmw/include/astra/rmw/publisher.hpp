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
#ifndef ASTRA_RMW_PUBLISHER_HPP_
#define ASTRA_RMW_PUBLISHER_HPP_

#include <cstddef>
#include <string>

#include "astra/rmw/qos.hpp"
#include "astra/rmw/types.hpp"

namespace astra
{
    namespace rmw
    {

        /// A typed writer on one topic, created by Participant::CreatePublisher().
        ///
        /// Lifetime: the object owns no entity the caller must destroy; it is destroyed
        /// through this interface (unique_ptr<Publisher>), which unregisters the
        /// underlying vendor writer. A Publisher may outlive its Participant: the
        /// methods that need the participant then fail with kNotInitialized instead of
        /// touching a destroyed participant (docs/design/astra_rmw.md §5), while the
        /// accessors, whose data the object owns, keep returning their last value.
        ///
        /// Threading: the accessors are const and safe from any thread; Publish() is
        /// safe from one thread at a time per publisher object, and different publishers
        /// may publish concurrently.
        class Publisher
        {
        public:
            virtual ~Publisher();

            /// Send @p message to every matched subscription.
            ///
            /// Postconditions on success: the message was either handed to the transport
            /// or, with no matched subscription, dropped without blocking (best effort
            /// semantics, docs/design/astra_rmw.md §7 case i). The call never blocks on
            /// discovery and never runs user code: a backend only enqueues and wakes the
            /// wait sets of its readers (docs/00-system-architecture.md §7).
            ///
            /// Errors: kInvalidArgument for an empty type_name/schema_hash,
            /// kNotInitialized when the participant or the backend is gone,
            /// kQosIncompatible when the local QoS cannot be satisfied,
            /// kBackendFailure for a vendor error.
            virtual Result Publish(const SerializedMessage& message) = 0;

            /// Number of subscriptions currently matched on this topic with a compatible
            /// type identity; 0 when nothing matched. A snapshot, not a subscription.
            virtual std::size_t MatchedSubscriptions() const = 0;

            /// The user facing topic name this publisher was created for; stable for the
            /// lifetime of the object.
            virtual const std::string& TopicName() const = 0;

            /// The QoS the publisher was created with; stable for the lifetime of the
            /// object.
            virtual const Qos& GetQos() const = 0;
        };

    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_PUBLISHER_HPP_
