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
#ifndef ASTRA_RMW_CYCLONEDDS_SRC_TYPED_TOPIC_HPP_
#define ASTRA_RMW_CYCLONEDDS_SRC_TYPED_TOPIC_HPP_

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>

#include <dds/dds.h>

#include "astra/rmw/participant.hpp"
#include "astra/rmw/publisher.hpp"
#include "astra/rmw/qos.hpp"
#include "astra/rmw/subscription.hpp"
#include "astra/rmw/types.hpp"

namespace astra
{
    namespace rmw
    {
        namespace cyclonedds
        {

            /// The DDS type of one topic: the name the DDS graph shows plus the descriptor
            /// that makes the topic a real type instead of the envelope.
            ///
            /// A null @c descriptor means "no real DDS type", i.e. the envelope path of
            /// docs/02-wire-protocol.md. That one field is the whole switch
            /// (docs/03-decisions.md D18/D21): there is no runtime flag, no per topic
            /// configuration key and no second selector anywhere else in this module.
            /// A bounded decoder of one type's XCDR1 bytes: true iff the @p size bytes at
            /// @p data are an encoding of the type that reads within those bytes.
            ///
            /// This is the gate between caller supplied bytes and Cyclone's CDR stream reader,
            /// which trusts every length prefix it finds and therefore must never see a payload
            /// nothing has bounded (docs/design/astra_rmw_cyclonedds_cpp.md §3.7). The contract
            /// is one-sided on purpose: returning false for a payload that happens to be valid
            /// only loses a sample, returning true for one that is not valid code
            /// reads outside @p data.
            using PayloadValidator = std::function<bool(const std::uint8_t* data, std::size_t size)>;

            struct DdsType
            {
                /// DDS type name of the topic, i.e. dds_topic_descriptor_t::m_typename.
                std::string type_name;
                /// The idlc generated descriptor of that type; nullptr for the envelope.
                const dds_topic_descriptor_t* descriptor{nullptr};
                /// The bounded decoder of the type, from the type support (§3.7). Empty when
                /// the type support offers none, and then CreateTypedPublisher() refuses the
                /// type instead of writing bytes nobody has bounded. A subscription does not
                /// need it: Take() reads through dds_take(), never through the CDR reader.
                PayloadValidator validate;
            };

            namespace detail
            {

                template <typename T, typename = void>
                struct HasDdsDescriptor : std::false_type
                {
                };

                template <typename T>
                struct HasDdsDescriptor<T,
                                        std::void_t<decltype(std::declval<const T&>().DdsDescriptor())>> : std::true_type
                {
                };

                /// True when @p T can bound-check its own XCDR1 bytes: a message_type plus a
                /// Deserialize(data, size, message) that refuses what does not fit.
                ///
                /// The probe is the same shape as astra::typesupport::TypeSupport<T> (§3.7);
                /// it is a template on purpose, so this module reads a type support without
                /// linking astra_typesupport (docs/00-system-architecture.md §3).
                template <typename T, typename = void>
                struct HasBoundedDecoder : std::false_type
                {
                };

                template <typename T>
                struct HasBoundedDecoder<
                    T, std::void_t<typename T::message_type,
                                   decltype(std::declval<const T&>().Deserialize(
                                       static_cast<const std::uint8_t*>(nullptr), std::declval<std::size_t>(),
                                       std::declval<typename T::message_type*>()))>> : std::true_type
                {
                };

            } // namespace detail

            /// The DDS type behind @p type_support -- "the type is the switch"
            /// (docs/03-decisions.md D21), spelled once.
            ///
            /// A type support that exposes DdsDescriptor() describes a real DDS type: that is
            /// astra::typesupport::TypeSupport<T> of an IDL type, whose generated header
            /// declares astra_idl_dds_descriptor(const T*). Everything else -- the protobuf
            /// class of the envelope path, which has no such accessor -- yields an empty name
            /// and a null descriptor, i.e. the envelope. Nothing here reads a flag.
            template <typename TypeSupport>
            DdsType MakeDdsType(const TypeSupport& type_support)
            {
                if constexpr (detail::HasDdsDescriptor<TypeSupport>::value)
                {
                    DdsType type;
                    type.type_name = type_support.TypeName();
                    type.descriptor = type_support.DdsDescriptor();
                    if constexpr (detail::HasBoundedDecoder<TypeSupport>::value)
                    {
                        // The type support's own bounded decoder is what produced these bytes
                        // in the first place, so "decodable" and "well formed" cannot drift
                        // apart the way they do between the writer and an unrelated validator
                        // (§3.7). The message is decoded into a scratch sample that is thrown
                        // away: only the verdict is used.
                        type.validate = [type_support](const std::uint8_t* data, std::size_t size)
                        {
                            typename TypeSupport::message_type scratch{};
                            return type_support.Deserialize(data, size, &scratch);
                        };
                    }
                    return type;
                }
                else
                {
                    static_cast<void>(type_support);
                    return DdsType{};
                }
            }

            /// The typed topic half of the backend: create a publisher or a subscription on a
            /// topic whose DDS type is @p type (docs/design/astra_rmw_cyclonedds_cpp.md
            /// "typed topic").
            ///
            /// astra_rmw::Participant is not extended (its Create* methods describe the
            /// envelope wire protocol, and the interface of that module is frozen per its ABI
            /// rules). This backend implements the extension instead:
            /// dynamic_cast<TypedParticipant*>(participant.get()) is how a caller that holds a
            /// type support -- see MakeDdsType() -- reaches the typed path.
            ///
            /// Errors match CreatePublisher()/CreateSubscription() of the interface, plus
            /// kInvalidArgument when @c type carries no descriptor (a caller on the envelope
            /// path has to use astra_rmw::Participant), kInvalidArgument when a typed publisher
            /// would get no bounded decoder for its bytes (§3.7) and kAlreadyExists when the
            /// topic name already exists with another DDS type.
            class TypedParticipant
            {
            public:
                virtual ~TypedParticipant() = default;

                /// Create a writer on @p topic carrying the real DDS type @p type.
                ///
                /// @param[out] out receives the publisher, or nullptr on failure.
                virtual Result CreateTypedPublisher(const std::string& topic, const DdsType& type, const Qos& qos,
                                                    std::unique_ptr<Publisher>* out) = 0;

                /// Create a reader on @p topic carrying the real DDS type @p type.
                ///
                /// @param capacity as astra_rmw::Participant::CreateSubscription().
                virtual Result CreateTypedSubscription(const std::string& topic, const DdsType& type,
                                                       const Qos& qos, std::size_t capacity,
                                                       std::unique_ptr<Subscription>* out) = 0;
            };

        } // namespace cyclonedds
    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_CYCLONEDDS_SRC_TYPED_TOPIC_HPP_
