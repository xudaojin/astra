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
#include "astra/rmw_fastrtps/detail/wire_message.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include <fastcdr/Cdr.h>
#include <fastcdr/FastBuffer.h>
#include <fastdds/rtps/common/SerializedPayload.h>

#include "astra/rmw_fastrtps/backend.hpp"
#include "astra/rmw_fastrtps/detail/dds_error.hpp"

namespace astra
{
    namespace rmw
    {
        namespace fastrtps
        {
            namespace
            {

                using eprosima::fastcdr::Cdr;
                using eprosima::fastcdr::CdrVersion;
                using eprosima::fastcdr::FastBuffer;
                using eprosima::fastrtps::rtps::SerializedPayload_t;
                // CDR_LE is a preprocessor constant of the RTPS layer (0x0001), not a namespaced
                // symbol: the payload field carries it in host order while the 4 header bytes
                // written by FastCDR encode it in network order.
                constexpr std::uint16_t kCdrLittleEndian = CDR_LE;

                /// RTPS representation header: 4 bytes that precede the CDR body and are not
                /// part of it for alignment purposes (RTPS 2.3 §10).
                constexpr std::size_t kRepresentationHeaderSize = 4;

                std::size_t AlignTo(std::size_t offset, std::size_t alignment)
                {
                    const std::size_t remainder = offset % alignment;
                    return remainder == 0 ? offset : offset + (alignment - remainder);
                }

                /// Wire length of a string member: 32 bit length (including the NUL) plus the
                /// characters.
                std::size_t StringWireSize(const std::string& value)
                {
                    return sizeof(std::uint32_t) + value.size() + 1;
                }

            } // namespace

            std::size_t SerializedWireSize(const WireMessage& message)
            {
                // Positions are body relative, exactly like the Cyclone DDS serializer that
                // produces the peer bytes (docs/design §6.4 c).
                std::size_t offset = 0;
                offset += sizeof(std::uint8_t); // version_major
                offset += sizeof(std::uint8_t); // version_minor
                offset = AlignTo(offset, 4);
                offset += StringWireSize(message.type_name);
                offset = AlignTo(offset, 4);
                offset += StringWireSize(message.schema_hash);
                offset += sizeof(std::uint8_t); // flags
                offset = AlignTo(offset, 8);
                offset += sizeof(std::int64_t); // sequence_number
                offset += sizeof(std::int64_t); // stamp_sec
                offset = AlignTo(offset, 4);
                offset += sizeof(std::uint32_t); // stamp_nanosec
                offset = AlignTo(offset, 4);
                offset += sizeof(std::uint32_t) + message.payload.size();
                return kRepresentationHeaderSize + offset;
            }

            bool SerializeWireMessage(const WireMessage& message, SerializedPayload_t* payload)
            {
                if (payload == nullptr || payload->data == nullptr || payload->max_size == 0)
                {
                    return false;
                }
                const std::size_t needed = SerializedWireSize(message);
                if (needed > payload->max_size)
                {
                    return false;
                }
                // Deterministic padding: FastCDR advances the write position over alignment
                // gaps without writing them, so an uninitialised pool buffer would put garbage
                // where the peer expects padding bytes.
                std::memset(payload->data, 0, needed);
                try
                {
                    FastBuffer buffer(reinterpret_cast<char*>(payload->data), payload->max_size);
                    Cdr serializer(buffer, Cdr::DEFAULT_ENDIAN, CdrVersion::DDS_CDR);
                    serializer.serialize_encapsulation();
                    serializer << message.version_major;
                    serializer << message.version_minor;
                    serializer << message.type_name;
                    serializer << message.schema_hash;
                    serializer << message.flags;
                    serializer << message.sequence_number;
                    serializer << message.stamp_sec;
                    serializer << message.stamp_nanosec;
                    serializer << message.payload;
                    payload->length = static_cast<std::uint32_t>(serializer.get_serialized_data_length());
                    payload->encapsulation = kCdrLittleEndian;
                    return true;
                }
                catch (const std::exception&)
                {
                    return false;
                }
            }

            bool DeserializeWireMessage(const SerializedPayload_t& payload, WireMessage* message)
            {
                if (message == nullptr || payload.data == nullptr || payload.length <= kRepresentationHeaderSize)
                {
                    return false;
                }
                try
                {
                    FastBuffer buffer(reinterpret_cast<char*>(payload.data), payload.length);
                    Cdr deserializer(buffer, Cdr::DEFAULT_ENDIAN, CdrVersion::DDS_CDR);
                    deserializer.read_encapsulation();

                    WireMessage decoded;
                    deserializer >> decoded.version_major;
                    deserializer >> decoded.version_minor;
                    deserializer >> decoded.type_name;
                    deserializer >> decoded.schema_hash;
                    deserializer >> decoded.flags;
                    deserializer >> decoded.sequence_number;
                    deserializer >> decoded.stamp_sec;
                    deserializer >> decoded.stamp_nanosec;
                    deserializer >> decoded.payload;
                    *message = std::move(decoded);
                    return true;
                }
                catch (const std::exception&)
                {
                    return false;
                }
            }

            std::vector<std::uint8_t> SerializeToBytes(const WireMessage& message)
            {
                std::vector<std::uint8_t> bytes(SerializedWireSize(message));
                SerializedPayload_t payload;
                // The payload borrows the vector; SerializedPayload_t owns and frees its data
                // pointer, so the borrow is released before its destructor runs.
                payload.data = bytes.data();
                payload.max_size = static_cast<std::uint32_t>(bytes.size());
                const bool written = SerializeWireMessage(message, &payload);
                payload.data = nullptr;
                payload.max_size = 0;
                if (!written)
                {
                    return {};
                }
                bytes.resize(payload.length);
                return bytes;
            }

            Result EncodeWireMessage(const SerializedMessage& message, WireMessage* out)
            {
                if (out == nullptr)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "EncodeWireMessage",
                                        "the wire message output is null");
                }
                constexpr std::size_t kMaxPayload = std::numeric_limits<std::uint32_t>::max();
                if (message.payload.size() > kMaxPayload)
                {
                    return LocalFailure(ErrorCode::kSerializeFailed, "EncodeWireMessage",
                                        "the payload is " + std::to_string(message.payload.size()) +
                                            " bytes, above the 32 bit wire limit");
                }
                if (message.type_name.size() + 1 > kMaxPayload || message.schema_hash.size() + 1 > kMaxPayload)
                {
                    return LocalFailure(ErrorCode::kSerializeFailed, "EncodeWireMessage",
                                        "the type identity does not fit the 32 bit wire limit");
                }

                WireMessage wire;
                wire.version_major = kWireVersionMajor;
                wire.version_minor = kWireVersionMinor;
                wire.flags = kWireFlagProtobufPayload;
                wire.sequence_number = message.sequence_number;
                wire.stamp_sec = message.stamp_sec;
                wire.stamp_nanosec = message.stamp_nanosec;
                wire.type_name = message.type_name;
                wire.schema_hash = message.schema_hash;
                wire.payload = message.payload;
                *out = std::move(wire);
                return Result::Ok();
            }

            Result DecodeWireMessage(const WireMessage& wire, DecodedWireMessage* out)
            {
                if (out == nullptr)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "DecodeWireMessage",
                                        "the decoded message output is null");
                }
                DecodedWireMessage decoded;
                decoded.version_major = wire.version_major;
                decoded.version_minor = wire.version_minor;
                decoded.flags = wire.flags;
                decoded.message.type_name = wire.type_name;
                decoded.message.schema_hash = wire.schema_hash;
                decoded.message.sequence_number = wire.sequence_number;
                decoded.message.stamp_sec = wire.stamp_sec;
                decoded.message.stamp_nanosec = wire.stamp_nanosec;
                decoded.message.payload = wire.payload;
                *out = std::move(decoded);
                return Result::Ok();
            }

            WireMessageType::WireMessageType() : eprosima::fastdds::dds::TopicDataType()
            {
                setName(kDdsTypeName);
                // TopicDataType::m_typeSize is the payload size Fast DDS preallocates when it
                // creates a writer or reader history (TopicPayloadPool::get() returns null for a
                // zero size and get_payload_pool() then dereferences it, i.e. writer creation
                // crashes). Our envelope is unbounded because of sequence<octet>, so this is an
                // initial size, not a maximum: with the default PREALLOCATED_WITH_REALLOC policy
                // the pool grows for a larger payload (docs/design §3.4, §8.5).
                m_typeSize = static_cast<std::uint32_t>(kWireInitialPayloadSize);
                // The envelope is keyless (@final, no @key in the IDL); Fast DDS reads this flag
                // to decide the topic kind.
                m_isGetKeyDefined = false;
                // Never invent XTypes metadata: Cyclone advertises the type information
                // generated from the IDL, and an auto-filled one could only diverge
                // (docs/design §6.3 P3).
                auto_fill_type_object(false);
                auto_fill_type_information(false);
            }

            bool WireMessageType::serialize(void* data, SerializedPayload_t* payload)
            {
                if (data == nullptr)
                {
                    return false;
                }
                return SerializeWireMessage(*static_cast<const WireMessage*>(data), payload);
            }

            bool WireMessageType::deserialize(SerializedPayload_t* payload, void* data)
            {
                if (payload == nullptr || data == nullptr)
                {
                    return false;
                }
                return DeserializeWireMessage(*payload, static_cast<WireMessage*>(data));
            }

            std::function<std::uint32_t()> WireMessageType::getSerializedSizeProvider(void* data)
            {
                // Fast DDS calls the functor right before serialize(), with the same pointer;
                // computing lazily keeps one size rule for both paths.
                const WireMessage* message = static_cast<const WireMessage*>(data);
                return [message]() -> std::uint32_t
                {
                    if (message == nullptr)
                    {
                        return 0;
                    }
                    const std::size_t size = SerializedWireSize(*message);
                    return size > std::numeric_limits<std::uint32_t>::max() ? std::numeric_limits<std::uint32_t>::max()
                                                                            : static_cast<std::uint32_t>(size);
                };
            }

            void* WireMessageType::createData() { return new WireMessage(); }

            void WireMessageType::deleteData(void* data) { delete static_cast<WireMessage*>(data); }

            bool WireMessageType::getKey(void* data, eprosima::fastrtps::rtps::InstanceHandle_t* ihandle,
                                         bool force_md5)
            {
                // The envelope is a keyless type (@final, no @key in the IDL): there is no key
                // to extract, and Fast DDS only asks for one on keyed topics.
                static_cast<void>(data);
                static_cast<void>(ihandle);
                static_cast<void>(force_md5);
                return false;
            }

        } // namespace fastrtps
    } // namespace rmw
} // namespace astra
