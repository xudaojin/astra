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
#ifndef ASTRA_RMW_PARTICIPANT_HPP_
#define ASTRA_RMW_PARTICIPANT_HPP_

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

#include "astra/rmw/qos.hpp"
#include "astra/rmw/types.hpp"

namespace astra
{
    namespace rmw
    {

        class GuardCondition;
        class Publisher;
        class Subscription;
        class WaitSet;

        /// One communication participant: the object every entity of one process-wide
        /// context is created from, created by Backend::CreateParticipant().
        ///
        /// Lifetime: the participant does not own the entities created from it, and the
        /// entities do not own the participant. Destroying the participant invalidates
        /// every entity it created without touching them again: their fallible methods
        /// return kNotInitialized and their accessors keep returning the values they were
        /// created with (docs/design/astra_rmw.md §5). Destroying an entity first is
        /// equally valid; the participant keeps no dangling pointer to it.
        ///
        /// Threading: Create* and GetTopicNamesAndTypes() may be called concurrently
        /// from several threads. Every entity they produce is documented separately
        /// (Publisher, Subscription, WaitSet, GuardCondition).
        class Participant
        {
        public:
            virtual ~Participant();

            /// Create a writer on @p topic carrying @p type_name/@p schema_hash.
            ///
            /// @param[out] out receives the publisher, or nullptr on failure.
            ///
            /// Errors: kInvalidArgument (empty topic/type_name/schema_hash, invalid
            /// @p qos, null @p out), kNotInitialized (participant or backend destroyed),
            /// kAlreadyExists (the same topic/type identity is taken incompatibly),
            /// kBackendFailure (vendor error).
            virtual Result CreatePublisher(const std::string& topic, const std::string& type_name,
                                           const std::string& schema_hash, const Qos& qos,
                                           std::unique_ptr<Publisher>* out) = 0;

            /// Create a reader on @p topic expecting @p type_name/@p schema_hash with
            /// reader QoS @p qos.
            ///
            /// The reader QoS is not optional: DDS matching compares writer and reader QoS
            /// (reliability, durability, history, deadline), so a reliable writer paired
            /// with a reader that silently fell back to a backend default would never
            /// match — and would deliver nothing without any error. The value passed here
            /// is the one the reader is configured with, and GetQos() returns it verbatim.
            /// An incompatible writer/reader pair must be reported as kQosIncompatible
            /// instead of silently dropping samples (docs/00 §8).
            ///
            /// @param qos      reader QoS; must satisfy IsValid(), otherwise
            ///                 kInvalidArgument.
            /// @param capacity how many samples the reader may buffer per publisher before
            ///                 dropping the oldest; must be at least 1 (0 is
            ///                 kInvalidArgument). A hint: the backend may round it up to
            ///                 its own resource policy, but GetQos() must still report
            ///                 @p qos unchanged.
            /// @param[out] out receives the subscription, or nullptr on failure.
            ///
            /// Errors: kInvalidArgument (empty topic/type_name/schema_hash, invalid
            /// @p qos, capacity 0, null @p out), kNotInitialized, kAlreadyExists,
            /// kQosIncompatible, kBackendFailure.
            virtual Result CreateSubscription(const std::string& topic, const std::string& type_name,
                                              const std::string& schema_hash, const Qos& qos, std::size_t capacity,
                                              std::unique_ptr<Subscription>* out) = 0;

            /// Create a wait set owned by this participant. Errors as CreatePublisher().
            virtual Result CreateWaitSet(std::unique_ptr<WaitSet>* out) = 0;

            /// Create a guard condition owned by this participant. Errors as
            /// CreatePublisher().
            virtual Result CreateGuardCondition(std::unique_ptr<GuardCondition>* out) = 0;

            /// Snapshot of every topic the participant knows about: the ones it created
            /// plus, for a vendor that reports it, the ones discovered in the domain
            /// (docs/02-wire-protocol.md §7).
            ///
            /// @param[out] out cleared first, then filled; must not be null.
            /// @p type_name and @p schema_hash are the business identity of the topic, not
            /// the envelope type the vendor sees.
            ///
            /// Errors: kInvalidArgument (null @p out), kNotInitialized.
            virtual Result GetTopicNamesAndTypes(std::vector<TopicNameAndType>* out) const = 0;

            /// The domain this participant lives in, as configured through
            /// BackendOptions::domain; stable for the lifetime of the object.
            virtual const std::string& Domain() const = 0;
        };

    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_PARTICIPANT_HPP_
