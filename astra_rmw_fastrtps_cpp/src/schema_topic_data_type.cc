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
#include "astra/rmw_fastrtps/detail/schema_topic_data_type.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <utility>

namespace astra
{
    namespace rmw
    {
        namespace fastrtps
        {
            namespace
            {

                using eprosima::fastdds::dds::DataRepresentationId_t;
                using eprosima::fastrtps::rtps::SerializedPayload_t;

                /// RTPS representation header: the 4 bytes in front of the CDR body (RTPS 2.3
                /// §10.1). It is transport framing, not part of what TypeSupport<T> encodes and not
                /// part of what the rmw layer carries, so this class adds and strips it.
                constexpr std::size_t kRepresentationHeaderSize = 4;

                /// Representation identifier of an XCDR1 little endian body: byte 0 and 1 are the
                /// identifier (0x0001, CDR_LE) and bytes 2 and 3 are zero for XCDR1 (XCDR2 uses the
                /// same field as a version). This is byte for byte what FastCDR writes for
                /// CdrVersion::XCDRv1 and what Cyclone DDS writes for the same type, i.e. the
                /// representation astra::typesupport::TypeSupport<T> speaks.
                constexpr std::uint8_t kXcdr1LittleEndianIdentifier[2] = {0x00, 0x01};
                /// Same value as SerializedPayload_t::encapsulation (CDR_LE, host order).
                constexpr std::uint16_t kCdrLittleEndian = CDR_LE;

                /// Budget of one @c string member's characters, length prefix excluded.
                ///
                /// An IDL @c string may declare an upper bound, but the schema table carries it for
                /// bounded strings only; a budget keeps the answer independent of the shape of a
                /// sample nobody has seen yet. 4 KiB is "a report or a path, with room to spare";
                /// a longer string costs a payload growth, never a lost sample.
                constexpr std::size_t kStringBudget = 4096;

                /// Budget of the elements of an unbounded @c sequence member.
                constexpr std::size_t kSequenceElementBudget = 256;

                /// Size of one @optional member's parameter list header pair (a short header plus
                /// the extended header), the same 12 bytes astra_typesupport writes.
                constexpr std::size_t kOptionalHeaderSize = 12;

                /// Floor of the whole bound, representation header included. Fast DDS turns a zero
                /// payload size into a null payload pool and dereferences it while creating a
                /// writer (docs/design §8.5), so no type may end up below one byte.
                constexpr std::size_t kMinimumTypeSize = 1024;

                /// How deep SerializedSizeBound() follows nested type references. Generated tables
                /// are acyclic (IDL forward declared structs are rejected by S1), the guard only
                /// keeps a hand written table from recursing forever.
                constexpr std::size_t kMaxNestingDepth = 16;

                /// CDR natural alignment of one member of @p kind (XCDR1, docs/08 §5).
                std::size_t Alignment(astra::typesupport::FieldKind kind)
                {
                    switch (kind)
                    {
                    case astra::typesupport::FieldKind::kInt16:
                    case astra::typesupport::FieldKind::kUInt16:
                        return 2;
                    case astra::typesupport::FieldKind::kInt32:
                    case astra::typesupport::FieldKind::kUInt32:
                    case astra::typesupport::FieldKind::kFloat32:
                    case astra::typesupport::FieldKind::kEnum:
                    case astra::typesupport::FieldKind::kString8:
                    case astra::typesupport::FieldKind::kSequence:
                        return 4;
                    case astra::typesupport::FieldKind::kInt64:
                    case astra::typesupport::FieldKind::kUInt64:
                    case astra::typesupport::FieldKind::kFloat64:
                        return 8;
                    default:
                        return 1;
                    }
                }

                /// Serialized width of one scalar of @p kind; 0 for a composite or a variable
                /// length member.
                std::size_t ScalarWidth(astra::typesupport::FieldKind kind)
                {
                    switch (kind)
                    {
                    case astra::typesupport::FieldKind::kBool:
                    case astra::typesupport::FieldKind::kInt8:
                    case astra::typesupport::FieldKind::kUInt8:
                    case astra::typesupport::FieldKind::kChar8:
                        return 1;
                    case astra::typesupport::FieldKind::kInt16:
                    case astra::typesupport::FieldKind::kUInt16:
                        return 2;
                    case astra::typesupport::FieldKind::kInt32:
                    case astra::typesupport::FieldKind::kUInt32:
                    case astra::typesupport::FieldKind::kFloat32:
                    case astra::typesupport::FieldKind::kEnum:
                        return 4;
                    case astra::typesupport::FieldKind::kInt64:
                    case astra::typesupport::FieldKind::kUInt64:
                    case astra::typesupport::FieldKind::kFloat64:
                        return 8;
                    default:
                        return 0;
                    }
                }

                std::size_t EstimateType(const astra::typesupport::TypeDescriptor& type, std::size_t depth);

                /// Widest serialization of one element of @p field (sequence/array/map element).
                std::size_t EstimateElement(const astra::typesupport::FieldDescriptor& field, std::size_t depth)
                {
                    if (field.element != nullptr)
                    {
                        if (field.element->is_enum)
                        {
                            return 4;
                        }
                        return EstimateType(*field.element, depth + 1);
                    }
                    if (field.element_kind == astra::typesupport::FieldKind::kString8)
                    {
                        return 4 + kStringBudget;
                    }
                    const std::size_t width = ScalarWidth(field.element_kind);
                    // An element of an unknown kind cannot be bounded from the table; one budget
                    // unit keeps the answer finite without pretending it is exact.
                    return width == 0 ? kStringBudget : width;
                }

                /// Widest serialization of @p field, alignment slack included.
                std::size_t EstimateMember(const astra::typesupport::FieldDescriptor& field, std::size_t depth)
                {
                    std::size_t size = 0;
                    if (field.is_optional)
                    {
                        // A present @optional member is a parameter list entry: header pair plus its
                        // payload, and the payload follows the member's own layout.
                        size += kOptionalHeaderSize;
                    }
                    switch (field.kind)
                    {
                    case astra::typesupport::FieldKind::kString8:
                        size += 4 + kStringBudget;
                        break;
                    case astra::typesupport::FieldKind::kSequence:
                    {
                        const std::size_t elements =
                            field.bound > 0 ? static_cast<std::size_t>(field.bound) : kSequenceElementBudget;
                        size += 4 + elements * EstimateElement(field, depth);
                        break;
                    }
                    case astra::typesupport::FieldKind::kArray:
                        size += static_cast<std::size_t>(field.bound > 0 ? field.bound : 0) * EstimateElement(field, depth);
                        break;
                    case astra::typesupport::FieldKind::kStruct:
                    case astra::typesupport::FieldKind::kUnion:
                    case astra::typesupport::FieldKind::kMap:
                        size += field.element != nullptr ? EstimateType(*field.element, depth + 1) : 0;
                        break;
                    default:
                        // A scalar: its alignment may insert up to alignment-1 padding bytes before
                        // it, which is the only part of the layout this estimate has to guess.
                        size += Alignment(field.kind) - 1 + ScalarWidth(field.kind);
                        break;
                    }
                    return size;
                }

                std::size_t EstimateType(const astra::typesupport::TypeDescriptor& type, std::size_t depth)
                {
                    if (depth > kMaxNestingDepth)
                    {
                        return kStringBudget;
                    }
                    if (type.is_enum)
                    {
                        return 4;
                    }
                    std::size_t total = 0;
                    for (std::size_t index = 0; index < type.field_count; ++index)
                    {
                        total += EstimateMember(type.fields[index], depth);
                    }
                    return total;
                }

            } // namespace

            std::size_t SerializedSizeBound(const astra::typesupport::TypeDescriptor& type)
            {
                const std::size_t body = EstimateType(type, 0);
                const std::size_t limit = std::numeric_limits<std::uint32_t>::max();
                if (body > limit - kRepresentationHeaderSize)
                {
                    return limit;
                }
                return std::max(kMinimumTypeSize, body + kRepresentationHeaderSize);
            }

            SchemaTopicDataType::SchemaTopicDataType(std::string type_name, std::size_t max_serialized_size) :
                type_name_(std::move(type_name)), max_serialized_size_(max_serialized_size)
            {
                setName(type_name_.c_str());
                const std::size_t limit = std::numeric_limits<std::uint32_t>::max();
                m_typeSize = static_cast<std::uint32_t>(std::min(max_serialized_size_, limit));
                // Every generated astra_idl type is keyless (@final/@appendable, no @key member), so
                // Fast DDS must create a keyless topic.
                m_isGetKeyDefined = false;
                // Never invent XTypes metadata: the Cyclone endpoint of the same .idl advertises the
                // type information idlc generated, and an auto-filled one could only disagree with
                // it (docs/design "typed topic", 限制).
                auto_fill_type_object(false);
                auto_fill_type_information(false);
            }

            bool SchemaTopicDataType::serialize(void* data, SerializedPayload_t* payload)
            {
                const auto* sample = static_cast<const TypedSample*>(data);
                if (sample == nullptr || payload == nullptr || payload->data == nullptr)
                {
                    return false;
                }
                if (sample->bytes.size() > std::numeric_limits<std::size_t>::max() - kRepresentationHeaderSize)
                {
                    return false;
                }
                const std::size_t needed = kRepresentationHeaderSize + sample->bytes.size();
                if (needed > payload->max_size || needed > std::numeric_limits<std::uint32_t>::max())
                {
                    return false;
                }
                // The body is copied, never encoded again: astra::typesupport::TypeSupport<T>
                // produced these bytes and the peer decodes exactly them.
                payload->data[0] = kXcdr1LittleEndianIdentifier[0];
                payload->data[1] = kXcdr1LittleEndianIdentifier[1];
                payload->data[2] = 0;
                payload->data[3] = 0;
                if (!sample->bytes.empty())
                {
                    std::memcpy(payload->data + kRepresentationHeaderSize, sample->bytes.data(), sample->bytes.size());
                }
                payload->length = static_cast<std::uint32_t>(needed);
                payload->encapsulation = kCdrLittleEndian;
                return true;
            }

            bool SchemaTopicDataType::deserialize(SerializedPayload_t* payload, void* data)
            {
                auto* sample = static_cast<TypedSample*>(data);
                if (sample == nullptr || payload == nullptr || payload->data == nullptr)
                {
                    return false;
                }
                if (payload->length < kRepresentationHeaderSize)
                {
                    return false;
                }
                if (payload->data[0] != kXcdr1LittleEndianIdentifier[0] ||
                    payload->data[1] != kXcdr1LittleEndianIdentifier[1])
                {
                    // XCDR2 (0x0006/0x0007) or a big endian body: TypeSupport<T> speaks XCDR1 little
                    // endian only, so refusing is the honest answer; a transcoder is out of scope
                    // (docs/design "typed topic", 限制).
                    return false;
                }
                sample->bytes.assign(payload->data + kRepresentationHeaderSize,
                                     payload->data + payload->length);
                return true;
            }

            std::function<std::uint32_t()> SchemaTopicDataType::getSerializedSizeProvider(void* data)
            {
                // Fast DDS calls the functor before serialize(), with the same pointer, to size the
                // payload it hands over; computing lazily keeps one size rule for both paths.
                const TypedSample* sample = static_cast<const TypedSample*>(data);
                return [sample]() -> std::uint32_t
                {
                    if (sample == nullptr)
                    {
                        return 0;
                    }
                    const std::size_t size = kRepresentationHeaderSize + sample->bytes.size();
                    return size > std::numeric_limits<std::uint32_t>::max() ? std::numeric_limits<std::uint32_t>::max()
                                                                           : static_cast<std::uint32_t>(size);
                };
            }

            void* SchemaTopicDataType::createData() { return new TypedSample(); }

            void SchemaTopicDataType::deleteData(void* data) { delete static_cast<TypedSample*>(data); }

            bool SchemaTopicDataType::getKey(void* data, eprosima::fastrtps::rtps::InstanceHandle_t* ihandle,
                                             bool force_md5)
            {
                static_cast<void>(data);
                static_cast<void>(ihandle);
                static_cast<void>(force_md5);
                return false;
            }

            bool SchemaTopicDataType::is_plain(DataRepresentationId_t representation) const
            {
                // No representation of an arbitrary IDL type is its in-memory layout: the sample is
                // the encoded bytes, so Fast DDS must never take a zero-copy or loan shortcut.
                static_cast<void>(representation);
                return false;
            }

        } // namespace fastrtps
    } // namespace rmw
} // namespace astra
