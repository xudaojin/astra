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

#include <chrono>
#include <cstdint>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include <dds/dds.h>

#include "astra/rmw/types.hpp"
#include "astra/rmw_cyclonedds/backend.hpp"
#include "astra/rmw_cyclonedds/detail/topic_naming.hpp"
#include "astra/rmw_cyclonedds/detail/wire_codec.hpp"
#include "wire_message.h"

namespace
{

    using astra::rmw::SerializedMessage;
    using astra::rmw::cyclonedds::DecodedWireMessage;
    using astra::rmw::cyclonedds::DecodeWireMessage;
    using astra::rmw::cyclonedds::EncodeTopicName;
    using astra::rmw::cyclonedds::EncodeWireMessage;
    using astra::rmw::cyclonedds::FreeWireMessage;

    constexpr dds_domainid_t kTestDomain = 78;
    constexpr char kTopic[] = "/codec/round_trip";
    constexpr char kSchemaHash[] = "0123456789abcdef0123456789abcdef";
    constexpr char kTypeName[] = "astra.test.cyclonedds.v1.RoundTripState";

    constexpr std::chrono::milliseconds kDeliveryBudget(3000);
    constexpr std::chrono::milliseconds kPollSlice(10);

    SerializedMessage MakeMessage(std::size_t payload_size, std::int64_t sequence)
    {
        SerializedMessage message;
        message.type_name = kTypeName;
        message.schema_hash = kSchemaHash;
        message.payload.resize(payload_size);
        for (std::size_t index = 0; index < payload_size; ++index)
        {
            message.payload[index] = static_cast<std::uint8_t>((index + static_cast<std::size_t>(sequence)) & 0xFFU);
        }
        message.sequence_number = sequence;
        message.stamp_sec = 1700000000 + sequence;
        message.stamp_nanosec = 1000U + static_cast<std::uint32_t>(sequence);
        return message;
    }

    /// Round trip of the generated envelope through a real Cyclone DDS writer and
    /// reader: this is what proves the idlc descriptor, the encoding and the release
    /// path agree with the library, not only with this module.
    class DdsRoundTripTest : public ::testing::Test
    {
    protected:
        void SetUp() override
        {
            participant_ = dds_create_participant(kTestDomain, nullptr, nullptr);
            ASSERT_LT(0, participant_) << "dds_create_participant failed: " << participant_;

            std::string dds_name;
            ASSERT_TRUE(EncodeTopicName(kTopic, kSchemaHash, &dds_name));
            topic_ = dds_create_topic(participant_, &astra_dds_WireMessage_desc, dds_name.c_str(), nullptr, nullptr);
            ASSERT_LT(0, topic_);

            qos_ = dds_create_qos();
            ASSERT_NE(nullptr, qos_);
            dds_qset_reliability(qos_, DDS_RELIABILITY_RELIABLE, DDS_SECS(1));
            dds_qset_history(qos_, DDS_HISTORY_KEEP_LAST, 10);

            writer_ = dds_create_writer(participant_, topic_, qos_, nullptr);
            ASSERT_LT(0, writer_);
            reader_ = dds_create_reader(participant_, topic_, qos_, nullptr);
            ASSERT_LT(0, reader_);
        }

        void TearDown() override
        {
            if (qos_ != nullptr)
            {
                dds_delete_qos(qos_);
            }
            if (participant_ > 0)
            {
                dds_delete(participant_);
            }
        }

        bool Write(const SerializedMessage& message)
        {
            astra_dds_WireMessage* wire = nullptr;
            if (!EncodeWireMessage(message, &wire))
            {
                return false;
            }
            const dds_return_t written = dds_write(writer_, wire);
            FreeWireMessage(wire);
            return written >= 0;
        }

        /// Take one sample within kDeliveryBudget; false on timeout.
        bool Take(DecodedWireMessage* decoded)
        {
            const auto deadline = std::chrono::steady_clock::now() + kDeliveryBudget;
            for (;;)
            {
                astra_dds_WireMessage* sample = astra_dds_WireMessage__alloc();
                if (sample == nullptr)
                {
                    return false;
                }
                std::memset(sample, 0, sizeof(*sample));
                void* buffer[1] = {sample};
                dds_sample_info_t info;
                std::memset(&info, 0, sizeof(info));
                const dds_return_t received = dds_take(reader_, buffer, &info, 1, 1);
                if (received > 0 && info.valid_data)
                {
                    const bool ok = static_cast<bool>(DecodeWireMessage(*sample, decoded));
                    FreeWireMessage(sample);
                    return ok;
                }
                FreeWireMessage(sample);
                if (std::chrono::steady_clock::now() >= deadline)
                {
                    return false;
                }
                std::this_thread::sleep_for(kPollSlice);
            }
        }

        dds_entity_t participant_{DDS_ENTITY_NIL};
        dds_entity_t topic_{DDS_ENTITY_NIL};
        dds_entity_t writer_{DDS_ENTITY_NIL};
        dds_entity_t reader_{DDS_ENTITY_NIL};
        dds_qos_t* qos_{nullptr};
    };

} // namespace

TEST_F(DdsRoundTripTest, WritesAndTakesAnEmptyPayload)
{
    const SerializedMessage sent = MakeMessage(0, 1);
    ASSERT_TRUE(Write(sent));

    DecodedWireMessage decoded;
    ASSERT_TRUE(Take(&decoded));
    EXPECT_EQ(astra::rmw::cyclonedds::kWireVersionMajor, decoded.version_major);
    EXPECT_EQ(sent.type_name, decoded.message.type_name);
    EXPECT_EQ(sent.schema_hash, decoded.message.schema_hash);
    EXPECT_TRUE(decoded.message.payload.empty());
    EXPECT_EQ(sent.sequence_number, decoded.message.sequence_number);
}

TEST_F(DdsRoundTripTest, WritesAndTakesOneMegabyte)
{
    const SerializedMessage sent = MakeMessage(1024U * 1024U, 2);
    ASSERT_TRUE(Write(sent));

    DecodedWireMessage decoded;
    ASSERT_TRUE(Take(&decoded));
    ASSERT_EQ(sent.payload.size(), decoded.message.payload.size());
    EXPECT_EQ(0, std::memcmp(sent.payload.data(), decoded.message.payload.data(), sent.payload.size()));
    EXPECT_EQ(sent.stamp_sec, decoded.message.stamp_sec);
    EXPECT_EQ(sent.stamp_nanosec, decoded.message.stamp_nanosec);
}

TEST_F(DdsRoundTripTest, KeepsTheEnvelopeIdentityAcrossTheWire)
{
    const SerializedMessage sent = MakeMessage(16, 3);
    ASSERT_TRUE(Write(sent));

    DecodedWireMessage decoded;
    ASSERT_TRUE(Take(&decoded));
    EXPECT_EQ(astra::rmw::cyclonedds::kWireFlagProtobufPayload, decoded.flags);
    EXPECT_EQ(sent.type_name, decoded.message.type_name);
    EXPECT_EQ(sent.schema_hash, decoded.message.schema_hash);
}
