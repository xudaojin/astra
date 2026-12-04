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
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <dds/dds.h>

#include "astra/rmw/backend.hpp"
#include "astra/rmw/participant.hpp"
#include "astra/rmw/publisher.hpp"
#include "astra/rmw/qos.hpp"
#include "astra/rmw/subscription.hpp"
#include "astra/rmw/types.hpp"
#include "astra/rmw_cyclonedds/detail/backend.hpp"
#include "astra/rmw_cyclonedds/detail/subscription.hpp"
#include "astra/rmw_cyclonedds/detail/topic_naming.hpp"
#include "astra/rmw_cyclonedds/detail/wire_codec.hpp"
#include "wire_message.h"

namespace
{

    using astra::rmw::BackendOptions;
    using astra::rmw::ErrorCode;
    using astra::rmw::Participant;
    using astra::rmw::Publisher;
    using astra::rmw::Qos;
    using astra::rmw::Result;
    using astra::rmw::SerializedMessage;
    using astra::rmw::Subscription;
    using astra::rmw::cyclonedds::CycloneBackend;
    using astra::rmw::cyclonedds::CycloneSubscription;
    using astra::rmw::cyclonedds::EncodeTopicName;
    using astra::rmw::cyclonedds::EncodeWireMessage;
    using astra::rmw::cyclonedds::FreeWireMessage;

    constexpr dds_domainid_t kTestDomainValue = 77;
    constexpr char kTestDomain[] = "77";
    constexpr char kTopic[] = "/vehicle/state";
    constexpr char kTypeName[] = "astra.test.cyclonedds.v1.GuardedState";
    constexpr char kOtherTypeName[] = "astra.test.cyclonedds.v1.OtherState";
    constexpr char kSchemaHash[] = "0123456789abcdef0123456789abcdef";
    constexpr char kOtherSchemaHash[] = "fedcba9876543210fedcba9876543210";

    constexpr std::chrono::milliseconds kDeliveryBudget(3000);
    constexpr std::chrono::milliseconds kPollSlice(10);

    /// Records what the backend reports through the only channel it may use.
    struct SinkRecorder
    {
        std::size_t count{0};
        int last_severity{0};
        std::string last_message;
    };

    void RecordSink(void* user_data, int severity, const char* message)
    {
        auto* recorder = static_cast<SinkRecorder*>(user_data);
        if (recorder == nullptr)
        {
            return;
        }
        ++recorder->count;
        recorder->last_severity = severity;
        recorder->last_message = message == nullptr ? std::string() : std::string(message);
    }

    /// A writer that speaks the envelope directly, so a test can put a sample on the
    /// wire that the rmw interface itself can never produce (a foreign wire version).
    class RawEnvelopeWriter
    {
    public:
        RawEnvelopeWriter(const std::string& topic, const std::string& schema_hash)
        {
            participant_ = dds_create_participant(kTestDomainValue, nullptr, nullptr);
            if (participant_ <= 0)
            {
                return;
            }
            std::string dds_name;
            if (!EncodeTopicName(topic, schema_hash, &dds_name))
            {
                return;
            }
            topic_ = dds_create_topic(participant_, &astra_dds_WireMessage_desc, dds_name.c_str(), nullptr, nullptr);
            if (topic_ <= 0)
            {
                return;
            }
            qos_ = dds_create_qos();
            if (qos_ == nullptr)
            {
                return;
            }
            dds_qset_reliability(qos_, DDS_RELIABILITY_RELIABLE, DDS_SECS(1));
            dds_qset_history(qos_, DDS_HISTORY_KEEP_LAST, 10);
            writer_ = dds_create_writer(participant_, topic_, qos_, nullptr);
        }

        RawEnvelopeWriter(const RawEnvelopeWriter&) = delete;
        RawEnvelopeWriter& operator=(const RawEnvelopeWriter&) = delete;

        ~RawEnvelopeWriter()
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

        bool ok() const { return writer_ > 0; }

        bool WaitForMatch(std::chrono::milliseconds budget)
        {
            const auto deadline = std::chrono::steady_clock::now() + budget;
            for (;;)
            {
                dds_publication_matched_status_t status;
                std::memset(&status, 0, sizeof(status));
                if (dds_get_publication_matched_status(writer_, &status) >= 0 && status.current_count > 0)
                {
                    return true;
                }
                if (std::chrono::steady_clock::now() >= deadline)
                {
                    return false;
                }
                std::this_thread::sleep_for(kPollSlice);
            }
        }

        bool WriteWithVersion(const SerializedMessage& message, std::uint8_t version_major)
        {
            astra_dds_WireMessage* wire = nullptr;
            if (!EncodeWireMessage(message, &wire))
            {
                return false;
            }
            wire->version_major = version_major;
            const dds_return_t written = dds_write(writer_, wire);
            FreeWireMessage(wire);
            return written >= 0;
        }

    private:
        dds_entity_t participant_{DDS_ENTITY_NIL};
        dds_entity_t topic_{DDS_ENTITY_NIL};
        dds_entity_t writer_{DDS_ENTITY_NIL};
        dds_qos_t* qos_{nullptr};
    };

    class SchemaGuardTest : public ::testing::Test
    {
    protected:
        void SetUp() override
        {
            BackendOptions options;
            options.domain = kTestDomain;
            options.log_sink.log = &RecordSink;
            options.log_sink.user_data = &sink_;
            ASSERT_TRUE(backend_.Init(options)) << "Init() failed for domain " << kTestDomain;

            ASSERT_TRUE(backend_.CreateParticipant(&participant_));
            ASSERT_NE(nullptr, participant_.get());
            ASSERT_TRUE(participant_->CreatePublisher(kTopic, kTypeName, kSchemaHash, Qos{}, &publisher_));
            ASSERT_TRUE(participant_->CreateSubscription(kTopic, kTypeName, kSchemaHash, Qos{}, 8, &subscription_));
            subscription_impl_ = dynamic_cast<CycloneSubscription*>(subscription_.get());
            ASSERT_NE(nullptr, subscription_impl_);
        }

        void TearDown() override
        {
            subscription_impl_ = nullptr;
            subscription_.reset();
            publisher_.reset();
            participant_.reset();
            EXPECT_TRUE(backend_.Shutdown());
        }

        SerializedMessage Sample(std::int64_t sequence, const char* type_name = kTypeName,
                                 const char* schema_hash = kSchemaHash) const
        {
            SerializedMessage message;
            message.type_name = type_name;
            message.schema_hash = schema_hash;
            message.payload = {0x08, 0x96, 0x01, 0x00, 0xFF, 0x7F};
            message.sequence_number = sequence;
            message.stamp_sec = 1700000000 + sequence;
            message.stamp_nanosec = 123456789;
            return message;
        }

        /// One non blocking Take that must succeed without delivering anything.
        void ExpectEmptyTake()
        {
            SerializedMessage message;
            bool taken = true;
            bool has_more = true;
            const Result result = subscription_->Take(&message, &taken, &has_more);
            EXPECT_TRUE(result) << result.code_name() << ": " << result.message;
            EXPECT_FALSE(taken) << "a sample with a foreign identity must never be delivered";
            EXPECT_FALSE(has_more);
        }

        /// One blocking Take within the delivery budget.
        bool TakeWithinBudget(SerializedMessage* message)
        {
            const auto deadline = std::chrono::steady_clock::now() + kDeliveryBudget;
            for (;;)
            {
                bool taken = false;
                bool has_more = false;
                const Result result = subscription_->Take(message, &taken, &has_more);
                if (!result)
                {
                    ADD_FAILURE() << "Take failed: " << result.code_name() << ": " << result.message;
                    return false;
                }
                if (taken)
                {
                    return true;
                }
                if (std::chrono::steady_clock::now() >= deadline)
                {
                    return false;
                }
                std::this_thread::sleep_for(kPollSlice);
            }
        }

        CycloneBackend backend_;
        SinkRecorder sink_;
        std::unique_ptr<Participant> participant_;
        std::unique_ptr<Publisher> publisher_;
        std::unique_ptr<Subscription> subscription_;
        CycloneSubscription* subscription_impl_{nullptr};
    };

} // namespace

// docs/02-wire-protocol.md §3: a foreign schema hash is dropped, counted and
// reported once per topic - never returned by Take and never a crash.
TEST_F(SchemaGuardTest, DropsForeignSchemaHashAndReportsOnce)
{
    for (std::int64_t sequence = 0; sequence < 3; ++sequence)
    {
        ASSERT_TRUE(publisher_->Publish(Sample(sequence, kTypeName, kOtherSchemaHash)));
    }

    const auto deadline = std::chrono::steady_clock::now() + kDeliveryBudget;
    std::size_t observations = 0;
    while (subscription_impl_->Drops().schema_mismatch < 3 && std::chrono::steady_clock::now() < deadline)
    {
        ExpectEmptyTake();
        ++observations;
        std::this_thread::sleep_for(kPollSlice);
    }
    EXPECT_GT(observations, std::size_t{0});

    const CycloneSubscription::DropCounts drops = subscription_impl_->Drops();
    EXPECT_EQ(std::uint64_t{3}, drops.schema_mismatch);
    EXPECT_EQ(std::uint64_t{0}, drops.type_name_mismatch);
    EXPECT_EQ(std::uint64_t{0}, drops.version_mismatch);

    EXPECT_EQ(std::size_t{1}, sink_.count) << "a broken peer must not flood the log";
    EXPECT_EQ(2, sink_.last_severity) << "the drop is a warning, not an error";
    EXPECT_NE(std::string::npos, sink_.last_message.find(kOtherSchemaHash));
    EXPECT_NE(std::string::npos, sink_.last_message.find(kSchemaHash));
    EXPECT_NE(std::string::npos, sink_.last_message.find(kTopic));

    // A drop is per sample, not a broken subscription.
    const SerializedMessage matching = Sample(9);
    ASSERT_TRUE(publisher_->Publish(matching));
    SerializedMessage received;
    ASSERT_TRUE(TakeWithinBudget(&received)) << "the subscription stopped delivering after drops";
    EXPECT_EQ(matching.sequence_number, received.sequence_number);
    EXPECT_EQ(matching.schema_hash, received.schema_hash);
    EXPECT_EQ(matching.payload, received.payload);
    EXPECT_EQ(std::size_t{1}, sink_.count);
}

TEST_F(SchemaGuardTest, DropsForeignTypeName)
{
    ASSERT_TRUE(publisher_->Publish(Sample(1, kOtherTypeName, kSchemaHash)));
    ASSERT_TRUE(publisher_->Publish(Sample(2, kOtherTypeName, kSchemaHash)));

    const auto deadline = std::chrono::steady_clock::now() + kDeliveryBudget;
    while (subscription_impl_->Drops().type_name_mismatch < 2 && std::chrono::steady_clock::now() < deadline)
    {
        ExpectEmptyTake();
        std::this_thread::sleep_for(kPollSlice);
    }
    EXPECT_EQ(std::uint64_t{2}, subscription_impl_->Drops().type_name_mismatch);
    EXPECT_EQ(std::uint64_t{0}, subscription_impl_->Drops().schema_mismatch);
    EXPECT_EQ(std::size_t{1}, sink_.count);
    EXPECT_NE(std::string::npos, sink_.last_message.find(kOtherTypeName));
}

// docs/02-wire-protocol.md §8: a different major version is dropped and counted,
// and the sample never reaches the caller.
TEST_F(SchemaGuardTest, DropsForeignVersionMajor)
{
    RawEnvelopeWriter raw(kTopic, kSchemaHash);
    ASSERT_TRUE(raw.ok()) << "the raw envelope writer could not be created";
    ASSERT_TRUE(raw.WaitForMatch(std::chrono::milliseconds(3000))) << "the raw writer never matched the subscription";
    ASSERT_TRUE(raw.WriteWithVersion(Sample(5), 7));

    const auto deadline = std::chrono::steady_clock::now() + kDeliveryBudget;
    while (subscription_impl_->Drops().version_mismatch < 1 && std::chrono::steady_clock::now() < deadline)
    {
        ExpectEmptyTake();
        std::this_thread::sleep_for(kPollSlice);
    }
    EXPECT_EQ(std::uint64_t{1}, subscription_impl_->Drops().version_mismatch);
    EXPECT_EQ(std::size_t{1}, sink_.count);
    EXPECT_NE(std::string::npos, sink_.last_message.find("version"));
}

TEST_F(SchemaGuardTest, HasNoWarningsForAHealthySubscription)
{
    ASSERT_TRUE(publisher_->Publish(Sample(3)));
    SerializedMessage received;
    ASSERT_TRUE(TakeWithinBudget(&received));
    EXPECT_EQ(std::size_t{0}, sink_.count) << sink_.last_message;

    const CycloneSubscription::DropCounts drops = subscription_impl_->Drops();
    EXPECT_EQ(std::uint64_t{0}, drops.schema_mismatch);
    EXPECT_EQ(std::uint64_t{0}, drops.type_name_mismatch);
    EXPECT_EQ(std::uint64_t{0}, drops.version_mismatch);
    EXPECT_EQ(std::uint64_t{0}, drops.decode_failed);
}

TEST_F(SchemaGuardTest, RejectsNullTakeArguments)
{
    SerializedMessage message;
    bool taken = true;
    bool has_more = true;
    EXPECT_EQ(ErrorCode::kInvalidArgument, subscription_->Take(nullptr, &taken, &has_more).code);
    EXPECT_EQ(ErrorCode::kInvalidArgument, subscription_->Take(&message, nullptr, &has_more).code);
    EXPECT_EQ(ErrorCode::kInvalidArgument, subscription_->Take(&message, &taken, nullptr).code);
}
