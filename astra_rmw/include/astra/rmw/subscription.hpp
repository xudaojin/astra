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
#ifndef ASTRA_RMW_SUBSCRIPTION_HPP_
#define ASTRA_RMW_SUBSCRIPTION_HPP_

#include <cstddef>
#include <string>

#include "astra/rmw/qos.hpp"
#include "astra/rmw/types.hpp"

namespace astra
{
    namespace rmw
    {

        /// A typed reader on one topic, created by Participant::CreateSubscription().
        ///
        /// Lifetime and threading follow Publisher: destroyed through this interface, may
        /// outlive its Participant (operations then return kNotInitialized), accessors are
        /// const and safe from any thread, Take() is safe from one thread at a time per
        /// subscription object.
        class Subscription
        {
        public:
            virtual ~Subscription();

            /// Pop the oldest buffered sample into @p message without blocking.
            ///
            /// @param[out] message  receives the sample when it is taken; untouched
            ///                      otherwise. A null pointer is kInvalidArgument.
            /// @param[out] taken    set to true when a sample was copied, false when the
            ///                      queue is empty. Must not be null.
            /// @param[out] has_more set to true when another sample is already buffered,
            ///                      false otherwise. Must not be null.
            ///
            /// With an empty queue this is a success: Result::Ok() with *taken == false.
            /// A sample whose type_name or schema_hash does not match the subscription is
            /// dropped by the backend and is never returned here, even when the queue had
            /// to be drained to observe that (docs/02-wire-protocol.md §3; the drop is
            /// reported once per topic through the LogSink and counted, never as a crash).
            /// On failure *taken and *has_more are false and @p message is untouched.
            virtual Result Take(SerializedMessage* message, bool* taken, bool* has_more) = 0;

            /// Number of publishers currently matched on this topic with a compatible type
            /// identity; 0 when nothing matched.
            virtual std::size_t MatchedPublishers() const = 0;

            /// The user facing topic name; stable for the lifetime of the object.
            virtual const std::string& TopicName() const = 0;

            /// The type name passed to Participant::CreateSubscription(); stable for the
            /// lifetime of the object. Samples carrying another name are dropped.
            virtual const std::string& ExpectedTypeName() const = 0;

            /// The schema hash passed to Participant::CreateSubscription(); stable for the
            /// lifetime of the object. Samples carrying another hash are dropped, which is
            /// the only type mismatch defence the wire protocol has.
            virtual const std::string& ExpectedSchemaHash() const = 0;

            /// The QoS the subscription was created with; stable for the lifetime of the
            /// object (symmetric with Publisher::GetQos()).
            ///
            /// It is the reader half of the QoS compatibility contract: a reliable writer
            /// needs a reliable reader, otherwise the vendor refuses the match and no
            /// sample ever arrives. Diagnostics and the backend contract suite compare
            /// this value with the request to prove it reached the reader instead of being
            /// replaced by a backend default.
            virtual const Qos& GetQos() const = 0;
        };

    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_SUBSCRIPTION_HPP_
