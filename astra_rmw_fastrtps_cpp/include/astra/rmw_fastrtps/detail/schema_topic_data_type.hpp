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
#ifndef ASTRA_RMW_FASTRTPS_SRC_SCHEMA_TOPIC_DATA_TYPE_HPP_
#define ASTRA_RMW_FASTRTPS_SRC_SCHEMA_TOPIC_DATA_TYPE_HPP_

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

#include <fastdds/dds/topic/TopicDataType.hpp>
#include <fastdds/rtps/common/InstanceHandle.h>
#include <fastdds/rtps/common/SerializedPayload.h>

#include "astra/idl/idl_type_descriptor.hpp"
#include "astra/rmw/participant.hpp"
#include "astra/rmw/publisher.hpp"
#include "astra/rmw/qos.hpp"
#include "astra/rmw/subscription.hpp"

namespace astra
{
    namespace rmw
    {
        namespace fastrtps
        {

            /// The DDS type of one topic on this backend: the IDL fully qualified name the DDS
            /// graph shows plus the size bound of one sample (docs/design/astra_rmw_fastrtps_cpp.md
            /// "typed topic").
            ///
            /// A zero @c max_serialized_size means "no real DDS type", i.e. the envelope path of
            /// docs/02-wire-protocol.md. That one field is the whole switch (docs/03-decisions.md
            /// D18/D21): like the Cyclone backend there is no runtime flag and no per topic
            /// configuration key anywhere else in this module.
            struct DdsType
            {
                /// IDL fully qualified name, i.e. the DDS type_name (e.g.
                /// "aos::status::msg::DeviceInfo"), not the envelope type.
                std::string type_name;
                /// Upper bound of one XCDR1 sample body in bytes; 0 for the envelope.
                std::size_t max_serialized_size{0};
            };

            namespace detail
            {

                /// True when @c TypeSupport describes a real IDL type: it carries both the DDS type
                /// name and the schema table of that type (astra/idl/idl_type_descriptor.hpp).
                ///
                /// astra::typesupport::TypeSupport<T> of a generated IDL type has both; the
                /// protobuf class of the envelope path has neither, and a hand written support
                /// without a table stays on the envelope too. This is the Fast DDS spelling of
                /// Cyclone's "the type support exposes DdsDescriptor()" switch.
                template <typename TypeSupport, typename = void>
                struct HasSchemaTable : std::false_type
                {
                };

                template <typename TypeSupport>
                struct HasSchemaTable<
                    TypeSupport,
                    std::void_t<decltype(std::declval<const TypeSupport&>().TypeName()),
                                decltype(std::declval<const TypeSupport&>().Descriptor())>>
                    : std::is_same<std::remove_cv_t<std::remove_reference_t<
                                       decltype(std::declval<const TypeSupport&>().Descriptor())>>,
                                   astra::typesupport::TypeDescriptor>
                {
                };

            } // namespace detail

            /// Upper bound of one XCDR1 sample of @p type, representation header included.
            ///
            /// Why an estimate and not a proof: an IDL type may carry @c string and @c sequence
            /// members without an upper bound, and this backend registers no XTypes metadata from
            /// which a real bound could be derived (fastddsgen is not available, docs/03-decisions.md
            /// D18). The rule is therefore "the largest sample this table can describe with a
            /// budget per variable length member, plus alignment slack", floored at
            /// kMinimumTypeSize; schema_topic_data_type.cc spells the constants and the recursion.
            ///
            /// The price of an estimate: a sample larger than the bound still goes through -- Fast
            /// DDS grows the payload pool under the default PREALLOCATED_WITH_REALLOC policy -- but
            /// it costs a reallocation instead of coming out of the preallocated history.
            std::size_t SerializedSizeBound(const astra::typesupport::TypeDescriptor& type);

            /// The DDS type behind @p type_support -- "the type is the switch"
            /// (docs/03-decisions.md D21), spelled once.
            ///
            /// A type support that carries the schema table of its IDL type describes a real DDS
            /// type, and its DDS type name is the schema table's full_name, i.e. the same string
            /// idlc would emit for the Cyclone descriptor. Everything else -- the protobuf class
            /// of the envelope path, or a hand written support without a table -- yields a zero
            /// size bound, i.e. the envelope. Nothing here reads a flag.
            template <typename TypeSupport>
            DdsType MakeDdsType(const TypeSupport& type_support)
            {
                if constexpr (detail::HasSchemaTable<TypeSupport>::value)
                {
                    const astra::typesupport::TypeDescriptor& table = type_support.Descriptor();
                    const char* name = type_support.TypeName();
                    return DdsType{name == nullptr ? std::string() : std::string(name),
                                   SerializedSizeBound(table)};
                }
                else
                {
                    static_cast<void>(type_support);
                    return DdsType{};
                }
            }

            /// The sample this backend hands to Fast DDS on a typed topic: the XCDR1 body bytes of
            /// the user type, i.e. exactly @c SerializedMessage::payload.
            ///
            /// The RTPS representation header is not part of it: SchemaTopicDataType adds it in
            /// serialize() and strips it again in deserialize(), because the header is framing of
            /// the transport and not part of what astra::typesupport::TypeSupport<T> encodes.
            struct TypedSample
            {
                std::vector<std::uint8_t> bytes;
            };

            /// The generic @c TopicDataType of a typed topic: one implementation for every IDL type.
            ///
            /// Why generic instead of one generated class per type: fastddsgen is not available on
            /// this machine and the tree does not vendor its output (docs/03-decisions.md D18).
            /// What Fast DDS needs from a type is the DDS type name, the size of one sample, and
            /// bytes <-> sample; the rmw layer already holds the encoded bytes, so this class is a
            /// byte copier with a name -- it never encodes a member and knows no member name.
            ///
            /// XTypes: no TypeObject and no TypeInformation are registered (auto_fill_* disabled).
            /// Fast DDS then matches endpoints of one topic by type name, which is what makes a
            /// Fast DDS endpoint match the Cyclone endpoint of the same IDL type; the reverse --
            /// deriving metadata from this class -- could only invent a type description that
            /// disagrees with the one Cyclone publishes from the same .idl.
            ///
            /// @c is_bounded() and @c is_plain() are false on purpose: an IDL type here may carry
            /// unbounded members, and the sample is bytes, not the CDR layout of the type in
            /// memory. Both answers only steer Fast DDS away from zero-copy and loaned-sample
            /// paths, which cannot work on a byte copy anyway (docs/design "typed topic").
            class SchemaTopicDataType final : public eprosima::fastdds::dds::TopicDataType
            {
            public:
                /// @param type_name IDL fully qualified name; registered as the DDS type name.
                /// @param max_serialized_size bound of one sample from SerializedSizeBound().
                ///
                /// Precondition: @p type_name is not empty and @p max_serialized_size is not 0
                /// (a zero size makes Fast DDS create a null payload pool, docs/design §8.5).
                SchemaTopicDataType(std::string type_name, std::size_t max_serialized_size);
                ~SchemaTopicDataType() override = default;

                SchemaTopicDataType(const SchemaTopicDataType&) = delete;
                SchemaTopicDataType& operator=(const SchemaTopicDataType&) = delete;

                /// Copy the XCDR1 body of @p data (a TypedSample) into @p payload behind the 4 byte
                /// representation header. False when the payload cannot hold it -- never a silent
                /// truncation.
                bool serialize(void* data, eprosima::fastrtps::rtps::SerializedPayload_t* payload) override;

                /// Copy the body of @p payload into @p data (a TypedSample), rejecting a
                /// representation this backend cannot carry (XCDR2: TypeSupport<T> speaks XCDR1).
                bool deserialize(eprosima::fastrtps::rtps::SerializedPayload_t* payload, void* data) override;

                std::function<std::uint32_t()> getSerializedSizeProvider(void* data) override;

                void* createData() override;
                void deleteData(void* data) override;

                /// Typed topics are keyless: every generated type of astra_idl is keyless as well,
                /// and Fast DDS only asks for a key on a keyed topic.
                bool getKey(void* data, eprosima::fastrtps::rtps::InstanceHandle_t* ihandle,
                            bool force_md5) override;

                bool is_bounded() const override { return false; }
                bool is_plain() const override { return false; }
                bool is_plain(eprosima::fastdds::dds::DataRepresentationId_t representation) const override;

                /// The IDL name this type registered; same as the inherited getName().
                const std::string& type_name() const noexcept { return type_name_; }

                /// The bound this type was constructed with (SerializedSizeBound()).
                std::size_t max_serialized_size() const noexcept { return max_serialized_size_; }

            private:
                std::string type_name_;
                std::size_t max_serialized_size_{0};
            };

            /// The typed topic half of the backend: create a publisher or a subscription on a topic
            /// whose DDS type is @p type (docs/design/astra_rmw_fastrtps_cpp.md "typed topic").
            ///
            /// astra_rmw::Participant is not extended (its Create* methods describe the envelope
            /// wire protocol, and the interface of that module is frozen per its ABI rules). This
            /// backend implements the extension instead: dynamic_cast<TypedParticipant*>(
            /// participant.get()) is how a caller that holds a type support -- see MakeDdsType() --
            /// reaches the typed path. Same shape as the Cyclone backend, so the code that will
            /// use both in S4 is written once.
            ///
            /// Errors match CreatePublisher()/CreateSubscription() of the interface, plus
            /// kInvalidArgument when @c type carries no schema table (a caller on the envelope path
            /// has to use astra_rmw::Participant) and kAlreadyExists when the DDS type name is
            /// already registered in this participant with a different size bound, or when the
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
                virtual Result CreateTypedSubscription(const std::string& topic, const DdsType& type, const Qos& qos,
                                                       std::size_t capacity,
                                                       std::unique_ptr<Subscription>* out) = 0;
            };

        } // namespace fastrtps
    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_FASTRTPS_SRC_SCHEMA_TOPIC_DATA_TYPE_HPP_
