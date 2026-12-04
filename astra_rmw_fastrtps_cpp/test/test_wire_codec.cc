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

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include <fastdds/rtps/common/SerializedPayload.h>

#include "astra/rmw/types.hpp"
#include "astra/rmw_fastrtps/backend.hpp"
#include "astra/rmw_fastrtps/detail/wire_message.hpp"

#if defined(ASTRA_FASTRTPS_HAVE_CYCLONE_WIRE)
// Test only dependency: the Cyclone DDS envelope generated from the same single
// IDL copy. The byte comparison below is the interop premise P2/P5 evidence
// (docs/design §6.4 c).
#include <dds/cdr/dds_cdrstream.h>
#include <dds/ddsc/dds_public_alloc.h>

#include "wire_message.h"
#endif

namespace
{

    using astra::rmw::ErrorCode;
    using astra::rmw::Result;
    using astra::rmw::SerializedMessage;
    using astra::rmw::fastrtps::DecodedWireMessage;
    using astra::rmw::fastrtps::DecodeWireMessage;
    using astra::rmw::fastrtps::DeserializeWireMessage;
    using astra::rmw::fastrtps::EncodeWireMessage;
    using astra::rmw::fastrtps::kDdsTypeName;
    using astra::rmw::fastrtps::kWireFlagProtobufPayload;
    using astra::rmw::fastrtps::kWireVersionMajor;
    using astra::rmw::fastrtps::kWireVersionMinor;
    using astra::rmw::fastrtps::SerializedWireSize;
    using astra::rmw::fastrtps::SerializeToBytes;
    using astra::rmw::fastrtps::WireMessage;
    using astra::rmw::fastrtps::WireMessageType;
    using eprosima::fastrtps::rtps::SerializedPayload_t;

    constexpr char kTypeName[] = "astra.msg.v1.VehicleState";
    constexpr char kSchemaHash[] = "0123456789abcdef0123456789abcdef";

    WireMessage MakeSample(std::size_t payload_size = 6, std::string type_name = kTypeName,
                           std::string schema_hash = kSchemaHash)
    {
        WireMessage message;
        message.version_major = kWireVersionMajor;
        message.version_minor = kWireVersionMinor;
        message.type_name = std::move(type_name);
        message.schema_hash = std::move(schema_hash);
        message.flags = kWireFlagProtobufPayload;
        message.sequence_number = 7;
        message.stamp_sec = 1700000007;
        message.stamp_nanosec = 123456789;
        message.payload.resize(payload_size);
        for (std::size_t index = 0; index < payload_size; ++index)
        {
            message.payload[index] = static_cast<std::uint8_t>((index * 31 + 5) & 0xFF);
        }
        return message;
    }

    /// A payload that borrows an existing byte vector. Out parameter on purpose:
    /// SerializedPayload_t owns its data pointer, so returning one by value would
    /// free the same buffer twice.
    void Borrow(std::vector<std::uint8_t>* bytes, SerializedPayload_t* payload)
    {
        *payload = SerializedPayload_t();
        payload->data = bytes->data();
        payload->max_size = static_cast<std::uint32_t>(bytes->size());
        payload->length = static_cast<std::uint32_t>(bytes->size());
        payload->encapsulation = 0x0001;
    }

    /// Release a borrow so the payload destructor does not free the vector.
    void Unborrow(SerializedPayload_t* payload)
    {
        payload->data = nullptr;
        payload->max_size = 0;
        payload->length = 0;
    }

#if defined(ASTRA_FASTRTPS_HAVE_CYCLONE_WIRE)
    /// Serialize @p message with the Cyclone DDS CDR writer. Cyclone emits the CDR
    /// body only; its RTPS layer adds the representation header, which is why the
    /// comparison below skips the 4 header bytes of our payload.
    std::vector<std::uint8_t> CycloneBody(const WireMessage& message)
    {
        astra_dds_WireMessage wire;
        std::memset(&wire, 0, sizeof(wire));
        wire.version_major = message.version_major;
        wire.version_minor = message.version_minor;
        wire.flags = message.flags;
        wire.sequence_number = message.sequence_number;
        wire.stamp_sec = message.stamp_sec;
        wire.stamp_nanosec = message.stamp_nanosec;
        std::string type_name = message.type_name;
        std::string schema_hash = message.schema_hash;
        wire.type_name = const_cast<char*>(type_name.c_str());
        wire.schema_hash = const_cast<char*>(schema_hash.c_str());
        std::vector<std::uint8_t> payload = message.payload;
        wire.payload._buffer = payload.empty() ? nullptr : payload.data();
        wire.payload._length = static_cast<std::uint32_t>(payload.size());
        wire.payload._maximum = static_cast<std::uint32_t>(payload.size());

        dds_cdrstream_desc desc;
        dds_cdrstream_desc_from_topic_desc(&desc, &astra_dds_WireMessage_desc);

        dds_ostreamLE_t stream;
        dds_ostreamLE_init(&stream, &dds_cdrstream_default_allocator, 4096, 1);
        const bool written = dds_stream_write_sampleLE(&stream, &dds_cdrstream_default_allocator, &wire, &desc);
        std::vector<std::uint8_t> body;
        if (written)
        {
            body.assign(stream.x.m_buffer, stream.x.m_buffer + stream.x.m_index);
        }
        dds_ostreamLE_fini(&stream, &dds_cdrstream_default_allocator);
        dds_cdrstream_desc_fini(&desc, &dds_cdrstream_default_allocator);
        return body;
    }
#endif

} // namespace

// docs/design §6.3 P3: the DDS type name is the one Cyclone generates from the
// IDL. A different name would make the two backends silently never match.
TEST(WireCodec, TypeNameIsTheWireProtocolName)
{
    WireMessageType type;
    EXPECT_STREQ("astra::dds::WireMessage", type.getName());
    EXPECT_EQ(std::string(kDdsTypeName), std::string(type.getName()));
    EXPECT_FALSE(type.auto_fill_type_object()) << "an auto filled type object could only diverge from the Cyclone one";
    EXPECT_FALSE(type.auto_fill_type_information());
}

TEST(WireCodec, PayloadStartsWithTheStandardRepresentationHeader)
{
    const WireMessage message = MakeSample();
    const std::vector<std::uint8_t> bytes = SerializeToBytes(message);
    ASSERT_GE(bytes.size(), 4U);
    // CDR_LE (0x0001) in network byte order, options 0x0000.
    EXPECT_EQ(0x00, bytes[0]);
    EXPECT_EQ(0x01, bytes[1]);
    EXPECT_EQ(0x00, bytes[2]);
    EXPECT_EQ(0x00, bytes[3]);
}

TEST(WireCodec, SerializedSizeIsTheWrittenLength)
{
    const std::vector<std::size_t> payload_sizes = {0, 1, 3, 6, 64, 1024};
    for (const std::size_t payload_size : payload_sizes)
    {
        const WireMessage message = MakeSample(payload_size);
        const std::vector<std::uint8_t> bytes = SerializeToBytes(message);
        ASSERT_FALSE(bytes.empty());
        EXPECT_EQ(SerializedWireSize(message), bytes.size()) << "payload " << payload_size;

        WireMessageType type;
        WireMessage mutable_message = message;
        const std::function<std::uint32_t()> size = type.getSerializedSizeProvider(&mutable_message);
        ASSERT_TRUE(static_cast<bool>(size));
        EXPECT_EQ(static_cast<std::uint32_t>(bytes.size()), size());
    }
}

TEST(WireCodec, RoundTripsEveryField)
{
    const WireMessage sent = MakeSample(37, "astra.msg.v1.AnotherType", "fedcba9876543210fedcba9876543210");
    std::vector<std::uint8_t> bytes = SerializeToBytes(sent);
    ASSERT_FALSE(bytes.empty());

    SerializedPayload_t payload;
    Borrow(&bytes, &payload);
    WireMessage received;
    const bool decoded = DeserializeWireMessage(payload, &received);
    Unborrow(&payload);
    ASSERT_TRUE(decoded);

    EXPECT_EQ(sent.version_major, received.version_major);
    EXPECT_EQ(sent.version_minor, received.version_minor);
    EXPECT_EQ(sent.type_name, received.type_name);
    EXPECT_EQ(sent.schema_hash, received.schema_hash);
    EXPECT_EQ(sent.flags, received.flags);
    EXPECT_EQ(sent.sequence_number, received.sequence_number);
    EXPECT_EQ(sent.stamp_sec, received.stamp_sec);
    EXPECT_EQ(sent.stamp_nanosec, received.stamp_nanosec);
    EXPECT_EQ(sent.payload, received.payload);
}

TEST(WireCodec, RoundTripsEmptyStringsAndEmptyPayload)
{
    const WireMessage sent = MakeSample(0, "", "");
    std::vector<std::uint8_t> bytes = SerializeToBytes(sent);
    ASSERT_FALSE(bytes.empty());
    SerializedPayload_t payload;
    Borrow(&bytes, &payload);
    WireMessage received;
    const bool decoded = DeserializeWireMessage(payload, &received);
    Unborrow(&payload);
    ASSERT_TRUE(decoded);
    EXPECT_EQ(std::string(), received.type_name);
    EXPECT_EQ(std::string(), received.schema_hash);
    EXPECT_TRUE(received.payload.empty());
}

TEST(WireCodec, TopicDataTypeUsesTheSameCodec)
{
    WireMessageType type;
    WireMessage sent = MakeSample(11);
    SerializedPayload_t payload;
    payload.reserve(static_cast<std::uint32_t>(SerializedWireSize(sent)));
    ASSERT_TRUE(type.serialize(&sent, &payload));
    EXPECT_EQ(static_cast<std::uint32_t>(SerializedWireSize(sent)), payload.length);
    EXPECT_EQ(static_cast<std::uint16_t>(0x0001), payload.encapsulation);

    WireMessage received;
    ASSERT_TRUE(type.deserialize(&payload, &received));
    EXPECT_EQ(sent.type_name, received.type_name);
    EXPECT_EQ(sent.payload, received.payload);
}

TEST(WireCodec, RejectsTruncatedOrEmptyPayloads)
{
    const WireMessage sent = MakeSample(64);
    std::vector<std::uint8_t> bytes = SerializeToBytes(sent);

    WireMessage received;
    SerializedPayload_t empty;
    EXPECT_FALSE(DeserializeWireMessage(empty, &received));

    std::vector<std::uint8_t> header_only = {0x00, 0x01, 0x00, 0x00};
    SerializedPayload_t header_payload;
    Borrow(&header_only, &header_payload);
    const bool header_decoded = DeserializeWireMessage(header_payload, &received);
    Unborrow(&header_payload);
    EXPECT_FALSE(header_decoded);

    std::vector<std::uint8_t> truncated(bytes.begin(), bytes.end() - 16);
    SerializedPayload_t truncated_payload;
    Borrow(&truncated, &truncated_payload);
    const bool truncated_decoded = DeserializeWireMessage(truncated_payload, &received);
    Unborrow(&truncated_payload);
    EXPECT_FALSE(truncated_decoded)
        << "a sample cut in the middle of its payload must be rejected, not read past its end";

    // A too small destination buffer is refused instead of overflowing it.
    WireMessageType type;
    WireMessage mutable_sample = sent;
    SerializedPayload_t small;
    small.reserve(8);
    EXPECT_FALSE(type.serialize(&mutable_sample, &small));
    EXPECT_EQ(0U, small.length);
}

// docs/design §5.4: a higher minor version may append members; CDR allows the
// receiver to ignore trailing bytes, so a sample carrying them must still decode
// into the fields this backend knows.
TEST(WireCodec, IgnoresTrailingBytesFromAHigherMinorVersion)
{
    const WireMessage sent = MakeSample(17);
    std::vector<std::uint8_t> bytes = SerializeToBytes(sent);
    ASSERT_FALSE(bytes.empty());
    bytes.insert(bytes.end(), {0xAA, 0xBB, 0xCC, 0xDD, 0xEE});

    SerializedPayload_t payload;
    Borrow(&bytes, &payload);
    WireMessage received;
    const bool decoded = DeserializeWireMessage(payload, &received);
    Unborrow(&payload);
    ASSERT_TRUE(decoded) << "trailing bytes must not make a known message undecodable";
    EXPECT_EQ(sent.type_name, received.type_name);
    EXPECT_EQ(sent.schema_hash, received.schema_hash);
    EXPECT_EQ(sent.sequence_number, received.sequence_number);
    EXPECT_EQ(sent.payload, received.payload);
}

TEST(WireCodec, EncodeAndDecodeCarryTheEnvelopeIdentity)
{
    SerializedMessage message;
    message.type_name = kTypeName;
    message.schema_hash = kSchemaHash;
    message.payload = {0x08, 0x96, 0x01, 0x00, 0xFF, 0x7F};
    message.sequence_number = 42;
    message.stamp_sec = 1700000042;
    message.stamp_nanosec = 999;

    WireMessage wire;
    ASSERT_TRUE(EncodeWireMessage(message, &wire));
    EXPECT_EQ(kWireVersionMajor, wire.version_major);
    EXPECT_EQ(kWireVersionMinor, wire.version_minor);
    EXPECT_EQ(kWireFlagProtobufPayload, wire.flags);

    DecodedWireMessage decoded;
    ASSERT_TRUE(DecodeWireMessage(wire, &decoded));
    EXPECT_EQ(kWireVersionMajor, decoded.version_major);
    EXPECT_EQ(kWireVersionMinor, decoded.version_minor);
    EXPECT_EQ(kWireFlagProtobufPayload, decoded.flags);
    EXPECT_EQ(message.type_name, decoded.message.type_name);
    EXPECT_EQ(message.schema_hash, decoded.message.schema_hash);
    EXPECT_EQ(message.payload, decoded.message.payload);
    EXPECT_EQ(message.sequence_number, decoded.message.sequence_number);
    EXPECT_EQ(message.stamp_sec, decoded.message.stamp_sec);
    EXPECT_EQ(message.stamp_nanosec, decoded.message.stamp_nanosec);

    EXPECT_EQ(ErrorCode::kInvalidArgument, EncodeWireMessage(message, nullptr).code);
    EXPECT_EQ(ErrorCode::kInvalidArgument, DecodeWireMessage(wire, nullptr).code);
}

#if defined(ASTRA_FASTRTPS_HAVE_CYCLONE_WIRE)
// Interop premise P5 (docs/design §6.4 c): the same logical message, serialized
// by the Cyclone DDS writer and by FastCDR, must be byte for byte the same CDR
// body. If this fails, no QoS, type name or domain tuning can make the two
// backends talk.
TEST(WireCodec, MatchesTheCycloneSerializerByteForByte)
{
    struct Case
    {
        std::size_t payload_size;
        std::string type_name;
        std::string schema_hash;
    };
    const std::vector<Case> cases = {
        {0, kTypeName, kSchemaHash},
        {1, kTypeName, kSchemaHash},
        {6, "a", "0123456789abcdef0123456789abcdef"},
        {64, "astra.msg.v1.V", "fedcba9876543210fedcba9876543210"},
        {1024, "astra.msg.v1.VehicleState", kSchemaHash},
    };

    for (const Case& item : cases)
    {
        const WireMessage message = MakeSample(item.payload_size, item.type_name, item.schema_hash);
        const std::vector<std::uint8_t> ours = SerializeToBytes(message);
        const std::vector<std::uint8_t> theirs = CycloneBody(message);
        SCOPED_TRACE("payload " + std::to_string(item.payload_size) + ", type '" + item.type_name + "'");
        ASSERT_FALSE(ours.empty());
        ASSERT_FALSE(theirs.empty());
        ASSERT_EQ(theirs.size() + 4, ours.size())
            << "FastCDR writes exactly one 4 byte representation header before the body";
        const std::vector<std::uint8_t> our_body(ours.begin() + 4, ours.end());
        EXPECT_EQ(theirs, our_body);
    }
}

TEST(WireCodec, TypeNameEqualsTheCycloneRegisteredName)
{
    WireMessageType type;
    // The generated descriptor is what the Cyclone backend registers on its DDS
    // participant; the comparison is the run time half of P3.
    EXPECT_STREQ(astra_dds_WireMessage_desc.m_typename, type.getName());
}

TEST(WireCodec, DeserializesTheCycloneBodyWithTheStandardHeader)
{
    const WireMessage sent = MakeSample(9);
    const std::vector<std::uint8_t> theirs = CycloneBody(sent);
    ASSERT_FALSE(theirs.empty());

    std::vector<std::uint8_t> bytes = {0x00, 0x01, 0x00, 0x00};
    bytes.insert(bytes.end(), theirs.begin(), theirs.end());
    SerializedPayload_t payload;
    Borrow(&bytes, &payload);

    WireMessage received;
    const bool decoded = DeserializeWireMessage(payload, &received);
    Unborrow(&payload);
    ASSERT_TRUE(decoded);
    EXPECT_EQ(sent.type_name, received.type_name);
    EXPECT_EQ(sent.schema_hash, received.schema_hash);
    EXPECT_EQ(sent.sequence_number, received.sequence_number);
    EXPECT_EQ(sent.stamp_sec, received.stamp_sec);
    EXPECT_EQ(sent.stamp_nanosec, received.stamp_nanosec);
    EXPECT_EQ(sent.payload, received.payload);
}
#else
TEST(WireCodec, CycloneByteParityIsUnavailableInThisBuild)
{
    GTEST_SKIP() << "the Cyclone envelope was not built (astra_rmw_cyclonedds_cpp not in "
                    "ASTRA_ONLY); the round trip cases above still pin the codec";
}
#endif