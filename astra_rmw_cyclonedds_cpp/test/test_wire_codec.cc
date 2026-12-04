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
#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include <dds/dds.h>

#include "astra/rmw/types.hpp"
#include "astra/rmw_cyclonedds/backend.hpp"
#include "astra/rmw_cyclonedds/detail/wire_codec.hpp"
#include "wire_message.h"

namespace
{

    using astra::rmw::ErrorCode;
    using astra::rmw::SerializedMessage;
    using astra::rmw::cyclonedds::DecodedWireMessage;
    using astra::rmw::cyclonedds::DecodeWireMessage;
    using astra::rmw::cyclonedds::EncodeWireMessage;
    using astra::rmw::cyclonedds::FreeWireMessage;
    using astra::rmw::cyclonedds::kWireFlagProtobufPayload;
    using astra::rmw::cyclonedds::kWireVersionMajor;
    using astra::rmw::cyclonedds::kWireVersionMinor;

    constexpr char kSchemaHash[] = "0123456789abcdef0123456789abcdef";

    SerializedMessage MakeMessage(std::size_t payload_size)
    {
        SerializedMessage message;
        message.type_name = "astra.test.cyclonedds.v1.CodecState";
        message.schema_hash = kSchemaHash;
        message.payload.resize(payload_size);
        for (std::size_t index = 0; index < payload_size; ++index)
        {
            message.payload[index] = static_cast<std::uint8_t>((index * 37U + 11U) & 0xFFU);
        }
        message.sequence_number = 424242;
        message.stamp_sec = 1700000000;
        message.stamp_nanosec = 123456789;
        return message;
    }

} // namespace

TEST(WireCodec, RoundTripsAllFields)
{
    const SerializedMessage sent = MakeMessage(6);
    astra_dds_WireMessage* wire = nullptr;
    ASSERT_TRUE(EncodeWireMessage(sent, &wire));
    ASSERT_NE(nullptr, wire);

    // The envelope the wire protocol prescribes (docs/02-wire-protocol.md §2).
    EXPECT_EQ(kWireVersionMajor, wire->version_major);
    EXPECT_EQ(kWireVersionMinor, wire->version_minor);
    EXPECT_EQ(kWireFlagProtobufPayload, wire->flags);
    EXPECT_EQ(424242, wire->sequence_number);
    EXPECT_EQ(1700000000, wire->stamp_sec);
    EXPECT_EQ(123456789U, wire->stamp_nanosec);
    ASSERT_NE(nullptr, wire->payload._buffer);
    EXPECT_EQ(6U, wire->payload._length);
    EXPECT_TRUE(wire->payload._release) << "the payload buffer must be owned by the sample";

    DecodedWireMessage decoded;
    ASSERT_TRUE(DecodeWireMessage(*wire, &decoded));
    FreeWireMessage(wire);

    EXPECT_EQ(kWireVersionMajor, decoded.version_major);
    EXPECT_EQ(kWireVersionMinor, decoded.version_minor);
    EXPECT_EQ(kWireFlagProtobufPayload, decoded.flags);
    EXPECT_EQ(sent.type_name, decoded.message.type_name);
    EXPECT_EQ(sent.schema_hash, decoded.message.schema_hash);
    EXPECT_EQ(sent.payload, decoded.message.payload);
    EXPECT_EQ(sent.sequence_number, decoded.message.sequence_number);
    EXPECT_EQ(sent.stamp_sec, decoded.message.stamp_sec);
    EXPECT_EQ(sent.stamp_nanosec, decoded.message.stamp_nanosec);
}

TEST(WireCodec, RoundTripsEmptyPayload)
{
    const SerializedMessage sent = MakeMessage(0);
    astra_dds_WireMessage* wire = nullptr;
    ASSERT_TRUE(EncodeWireMessage(sent, &wire));
    ASSERT_NE(nullptr, wire);
    EXPECT_EQ(0U, wire->payload._length);
    EXPECT_EQ(nullptr, wire->payload._buffer) << "an empty payload must not allocate a buffer";

    DecodedWireMessage decoded;
    ASSERT_TRUE(DecodeWireMessage(*wire, &decoded));
    FreeWireMessage(wire);
    EXPECT_TRUE(decoded.message.payload.empty());
    EXPECT_EQ(sent.type_name, decoded.message.type_name);
}

TEST(WireCodec, RoundTripsOneMegabytePayload)
{
    const SerializedMessage sent = MakeMessage(1024U * 1024U);
    astra_dds_WireMessage* wire = nullptr;
    ASSERT_TRUE(EncodeWireMessage(sent, &wire));
    ASSERT_NE(nullptr, wire);
    EXPECT_EQ(1024U * 1024U, wire->payload._length);

    DecodedWireMessage decoded;
    ASSERT_TRUE(DecodeWireMessage(*wire, &decoded));
    FreeWireMessage(wire);
    ASSERT_EQ(sent.payload.size(), decoded.message.payload.size());
    EXPECT_EQ(0, std::memcmp(sent.payload.data(), decoded.message.payload.data(), sent.payload.size()));
}

TEST(WireCodec, RoundTripsNonAsciiTypeName)
{
    SerializedMessage sent = MakeMessage(3);
    // UTF-8 bytes, not a locale dependent encoding: the envelope stores bytes.
    sent.type_name = "astra.msg.v1.\xE8\xBD\xA6\xE8\xBE\x86\xE7\x8A\xB6\xE6\x80\x81";
    astra_dds_WireMessage* wire = nullptr;
    ASSERT_TRUE(EncodeWireMessage(sent, &wire));
    ASSERT_NE(nullptr, wire);
    ASSERT_NE(nullptr, wire->type_name);
    EXPECT_EQ(0, std::strcmp(sent.type_name.c_str(), wire->type_name));

    DecodedWireMessage decoded;
    ASSERT_TRUE(DecodeWireMessage(*wire, &decoded));
    FreeWireMessage(wire);
    EXPECT_EQ(sent.type_name, decoded.message.type_name);
}

// The codec is structural: it reports the wire version it found and leaves the
// compatibility decision to the subscription (docs/02-wire-protocol.md §8).
TEST(WireCodec, PreservesWireVersionFields)
{
    astra_dds_WireMessage* wire = nullptr;
    ASSERT_TRUE(EncodeWireMessage(MakeMessage(1), &wire));
    ASSERT_NE(nullptr, wire);
    wire->version_major = 7;
    wire->version_minor = 3;

    DecodedWireMessage decoded;
    EXPECT_TRUE(DecodeWireMessage(*wire, &decoded));
    EXPECT_EQ(7, decoded.version_major);
    EXPECT_EQ(3, decoded.version_minor);
    FreeWireMessage(wire);
}

TEST(WireCodec, RejectsMalformedWireMessage)
{
    // A null type_name.
    {
        astra_dds_WireMessage* wire = nullptr;
        ASSERT_TRUE(EncodeWireMessage(MakeMessage(2), &wire));
        ASSERT_NE(nullptr, wire);
        dds_free(wire->type_name);
        wire->type_name = nullptr;
        DecodedWireMessage decoded;
        const astra::rmw::Result result = DecodeWireMessage(*wire, &decoded);
        EXPECT_EQ(ErrorCode::kDeserializeFailed, result.code);
        EXPECT_FALSE(result.message.empty());
        EXPECT_EQ(std::string(), decoded.message.type_name) << "a rejected sample must not be filled in";
        FreeWireMessage(wire);
    }

    // A payload length without a buffer.
    {
        astra_dds_WireMessage* wire = nullptr;
        ASSERT_TRUE(EncodeWireMessage(MakeMessage(4), &wire));
        ASSERT_NE(nullptr, wire);
        dds_free(wire->payload._buffer);
        wire->payload._buffer = nullptr;
        DecodedWireMessage decoded;
        const astra::rmw::Result result = DecodeWireMessage(*wire, &decoded);
        EXPECT_EQ(ErrorCode::kDeserializeFailed, result.code);
        FreeWireMessage(wire);
    }

    // A length above the allocated maximum.
    {
        astra_dds_WireMessage* wire = nullptr;
        ASSERT_TRUE(EncodeWireMessage(MakeMessage(4), &wire));
        ASSERT_NE(nullptr, wire);
        wire->payload._maximum = 1;
        DecodedWireMessage decoded;
        const astra::rmw::Result result = DecodeWireMessage(*wire, &decoded);
        EXPECT_EQ(ErrorCode::kDeserializeFailed, result.code);
        FreeWireMessage(wire);
    }

    // A null schema_hash.
    {
        astra_dds_WireMessage* wire = nullptr;
        ASSERT_TRUE(EncodeWireMessage(MakeMessage(2), &wire));
        ASSERT_NE(nullptr, wire);
        dds_free(wire->schema_hash);
        wire->schema_hash = nullptr;
        DecodedWireMessage decoded;
        EXPECT_EQ(ErrorCode::kDeserializeFailed, DecodeWireMessage(*wire, &decoded).code);
        FreeWireMessage(wire);
    }
}

TEST(WireCodec, RejectsNullOutputs)
{
    EXPECT_EQ(ErrorCode::kInvalidArgument, EncodeWireMessage(MakeMessage(1), nullptr).code);

    astra_dds_WireMessage* wire = nullptr;
    ASSERT_TRUE(EncodeWireMessage(MakeMessage(1), &wire));
    ASSERT_NE(nullptr, wire);
    EXPECT_EQ(ErrorCode::kInvalidArgument, DecodeWireMessage(*wire, nullptr).code);
    FreeWireMessage(wire);
}

TEST(WireCodec, FreesEverythingItAllocated)
{
    // One megabyte, freed through the idlc generated helper: under ASAN this case
    // is what proves the payload buffer is released and not just the struct.
    for (std::size_t size : {0U, 1U, 4096U, 1024U * 1024U})
    {
        astra_dds_WireMessage* wire = nullptr;
        ASSERT_TRUE(EncodeWireMessage(MakeMessage(size), &wire));
        FreeWireMessage(wire);
    }
    FreeWireMessage(nullptr);
}
