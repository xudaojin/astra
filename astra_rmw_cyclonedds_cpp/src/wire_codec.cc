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
#include "astra/rmw_cyclonedds/detail/wire_codec.hpp"

#include <cstdint>
#include <cstring>
#include <limits>
#include <string>

#include <dds/dds.h>

#include "astra/rmw_cyclonedds/backend.hpp"
#include "astra/rmw_cyclonedds/detail/dds_error.hpp"

namespace astra
{
    namespace rmw
    {
        namespace cyclonedds
        {
            namespace
            {

                /// Copy @p value into a dds_alloc()ed NUL terminated buffer.
                char* AllocateString(const std::string& value)
                {
                    char* buffer = static_cast<char*>(dds_alloc(value.size() + 1));
                    if (buffer == nullptr)
                    {
                        return nullptr;
                    }
                    std::memcpy(buffer, value.data(), value.size());
                    buffer[value.size()] = '\0';
                    return buffer;
                }

            } // namespace

            Result EncodeWireMessage(const SerializedMessage& message, astra_dds_WireMessage** out)
            {
                if (out == nullptr)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "EncodeWireMessage", "the sample output is null");
                }
                *out = nullptr;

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

                astra_dds_WireMessage* wire = astra_dds_WireMessage__alloc();
                if (wire == nullptr)
                {
                    return LocalFailure(ErrorCode::kSerializeFailed, "EncodeWireMessage",
                                        "allocating the wire sample failed");
                }
                std::memset(wire, 0, sizeof(*wire));
                wire->version_major = kWireVersionMajor;
                wire->version_minor = kWireVersionMinor;
                wire->flags = kWireFlagProtobufPayload;
                wire->sequence_number = message.sequence_number;
                wire->stamp_sec = message.stamp_sec;
                wire->stamp_nanosec = message.stamp_nanosec;

                wire->type_name = AllocateString(message.type_name);
                wire->schema_hash = AllocateString(message.schema_hash);
                if (wire->type_name == nullptr || wire->schema_hash == nullptr)
                {
                    FreeWireMessage(wire);
                    return LocalFailure(ErrorCode::kSerializeFailed, "EncodeWireMessage",
                                        "allocating the type identity failed");
                }

                if (!message.payload.empty())
                {
                    const std::uint32_t size = static_cast<std::uint32_t>(message.payload.size());
                    auto* buffer = static_cast<std::uint8_t*>(dds_alloc(size));
                    if (buffer == nullptr)
                    {
                        FreeWireMessage(wire);
                        return LocalFailure(ErrorCode::kSerializeFailed, "EncodeWireMessage",
                                            "allocating " + std::to_string(size) + " payload bytes failed");
                    }
                    std::memcpy(buffer, message.payload.data(), size);
                    wire->payload._buffer = buffer;
                    wire->payload._maximum = size;
                    wire->payload._length = size;
                    // The buffer belongs to the sample: without this flag dds_stream_free_sample_seq
                    // leaves it behind (a 1 MB leak per published sample).
                    wire->payload._release = true;
                }

                *out = wire;
                return Result::Ok();
            }

            void FreeWireMessage(astra_dds_WireMessage* wire)
            {
                if (wire != nullptr)
                {
                    astra_dds_WireMessage_free(wire, DDS_FREE_ALL);
                }
            }

            Result DecodeWireMessage(const astra_dds_WireMessage& wire, DecodedWireMessage* out)
            {
                if (out == nullptr)
                {
                    return LocalFailure(ErrorCode::kInvalidArgument, "DecodeWireMessage",
                                        "the decoded message output is null");
                }
                if (wire.type_name == nullptr)
                {
                    return LocalFailure(ErrorCode::kDeserializeFailed, "DecodeWireMessage",
                                        "the sample carries no type_name");
                }
                if (wire.schema_hash == nullptr)
                {
                    return LocalFailure(ErrorCode::kDeserializeFailed, "DecodeWireMessage",
                                        "the sample carries no schema_hash");
                }
                if (wire.payload._length > 0 && wire.payload._buffer == nullptr)
                {
                    return LocalFailure(ErrorCode::kDeserializeFailed, "DecodeWireMessage",
                                        "the sample declares " + std::to_string(wire.payload._length) +
                                            " payload bytes but carries no buffer");
                }
                if (wire.payload._maximum != 0 && wire.payload._length > wire.payload._maximum)
                {
                    return LocalFailure(ErrorCode::kDeserializeFailed, "DecodeWireMessage",
                                        "the sample declares " + std::to_string(wire.payload._length) +
                                            " payload bytes over a maximum of " +
                                            std::to_string(wire.payload._maximum));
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
                decoded.message.payload.assign(wire.payload._buffer, wire.payload._buffer + wire.payload._length);
                *out = std::move(decoded);
                return Result::Ok();
            }

        } // namespace cyclonedds
    } // namespace rmw
} // namespace astra
