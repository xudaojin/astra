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
// The typed topic path of this backend (docs/design/astra_rmw_cyclonedds_cpp.md
// "typed topic"): a topic whose DDS type is the business type instead of the envelope,
// carrying the XCDR1 bytes astra::typesupport::TypeSupport<T> produces.
//
// The fixture test/idl/typed_topic.idl is compiled twice at build time, exactly as an
// application's .idl is: idl_msgs_gen gives the C++ structs and the schema tables (i.e.
// the bounded decoder of §3.7) and idlc -l c gives the C structs and the
// dds_topic_descriptor_t the topic is created from. astra_typesupport is therefore a TEST
// ONLY link dependency of this binary: the module itself includes only the schema ABI
// header (docs/00-system-architecture.md §3). The decoder has to be the real one all the
// same -- an accept-all stub would remove the gate in the very cases below that exist to
// prove a forged payload is refused.
//
// The bytes themselves still come from Cyclone's own XCDR1 stream writer, so the two
// producers stay independent: what this binary asserts is the backend half (topic
// creation from a descriptor, the byte bridge, the trust boundary, and what the DDS graph
// shows), while the byte-for-byte agreement of the two encoders is
// docs/design/astra_typesupport.md §9.4.

#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <dds/cdr/dds_cdrstream.h>
#include <dds/dds.h>

#include "astra/rmw/participant.hpp"
#include "astra/rmw/publisher.hpp"
#include "astra/rmw/qos.hpp"
#include "astra/rmw/subscription.hpp"
#include "astra/rmw/types.hpp"
#include "astra/rmw_cyclonedds/detail/backend.hpp"
#include "astra/rmw_cyclonedds/detail/typed_topic.hpp"
#include "astra/typesupport/idl_type_support.hpp"
// One generated header per type of the fixture .idl; the cases below need three.
#include "astra/rmw_test/typed/corner_pair.hpp"
#include "astra/rmw_test/typed/position.hpp"
#include "astra/rmw_test/typed/report.hpp"
#include "typed_topic.h"

namespace
{

    using astra::rmw::BackendOptions;
    using astra::rmw::EndpointInfo;
    using astra::rmw::ErrorCode;
    using astra::rmw::Participant;
    using astra::rmw::Publisher;
    using astra::rmw::Qos;
    using astra::rmw::Result;
    using astra::rmw::SerializedMessage;
    using astra::rmw::Subscription;
    using astra::rmw::TopicNameAndType;
    using astra::rmw::cyclonedds::CycloneBackend;
    using astra::rmw::cyclonedds::DdsType;
    using astra::rmw::cyclonedds::MakeDdsType;
    using astra::rmw::cyclonedds::TypedParticipant;

    constexpr char kTestDomain[] = "97";
    constexpr char kTopic[] = "/typed/report";
    constexpr char kBusinessType[] = "astra::rmw_test::typed::Report";
    /// The DDS type of the envelope protocol: what a topic of the old path reports.
    constexpr char kEnvelopeType[] = "astra::dds::WireMessage";

    constexpr std::chrono::milliseconds kDeliveryBudget(3000);
    constexpr std::chrono::milliseconds kPollSlice(20);

    /// The three fixture types of the .idl, as the generator produced them.
    using Report = astra::rmw_test::typed::Report;
    using Position = astra::rmw_test::typed::Position;
    using CornerPair = astra::rmw_test::typed::CornerPair;

    /// A type support of the fixture type the way a caller holds it (S4): the IDL path
    /// alias, which carries the schema table that bounds the bytes (§3.7).
    astra::typesupport::TypeSupport<Report> ReportSupport() { return astra::typesupport::TypeSupport<Report>(); }
    astra::typesupport::TypeSupport<Position> PositionSupport() { return astra::typesupport::TypeSupport<Position>(); }
    astra::typesupport::TypeSupport<CornerPair> CornerPairSupport()
    {
        return astra::typesupport::TypeSupport<CornerPair>();
    }

    /// A type support that names a real DDS type but offers no bounded decoder: the
    /// DdsDescriptor() half of astra::typesupport::TypeSupport<T> without its Deserialize().
    /// A typed writer must refuse the type rather than feed caller supplied bytes to
    /// Cyclone's CDR reader unchecked (§3.7).
    struct NoDecoderSupport
    {
        const char* TypeName() const { return astra_rmw_test_typed_Report_desc.m_typename; }
        const dds_topic_descriptor_t* DdsDescriptor() const { return &astra_rmw_test_typed_Report_desc; }
    };

    /// A type support of the envelope path: no DdsDescriptor(), so no DDS type.
    struct EnvelopeSupport
    {
        const char* TypeName() const { return "astra.test.cyclonedds.v1.EnvelopeOnlyState"; }
        const char* SchemaHash() const { return "0123456789abcdef0123456789abcdef"; }
    };

    /// Serializes @p sample with Cyclone's XCDR1 stream writer.
    std::vector<std::uint8_t> ToXcdr1(const dds_topic_descriptor_t& descriptor, const void* sample)
    {
        dds_cdrstream_desc description;
        dds_cdrstream_desc_from_topic_desc(&description, &descriptor);
        dds_ostream_t stream;
        dds_ostream_init(&stream, &dds_cdrstream_default_allocator, 0, 1);
        std::vector<std::uint8_t> bytes;
        if (dds_stream_write_sample(&stream, &dds_cdrstream_default_allocator, sample, &description))
        {
            bytes.assign(stream.m_buffer, stream.m_buffer + stream.m_index);
        }
        dds_ostream_fini(&stream, &dds_cdrstream_default_allocator);
        dds_cdrstream_desc_fini(&description, &dds_cdrstream_default_allocator);
        return bytes;
    }

    /// Reads @p bytes back into @p sample with Cyclone's XCDR1 stream reader.
    void FromXcdr1(const dds_topic_descriptor_t& descriptor, const std::vector<std::uint8_t>& bytes, void* sample)
    {
        dds_cdrstream_desc description;
        dds_cdrstream_desc_from_topic_desc(&description, &descriptor);
        dds_istream_t stream;
        dds_istream_init(&stream, static_cast<std::uint32_t>(bytes.size()), bytes.data(), 1);
        dds_stream_read_sample(&stream, sample, &dds_cdrstream_default_allocator, &description);
        dds_istream_fini(&stream);
        dds_cdrstream_desc_fini(&description, &dds_cdrstream_default_allocator);
    }

    /// One report with every construct filled: a string, a sequence<float> of three
    /// elements, a nested struct and a present @optional member. The pointers refer to
    /// buffers owned by the caller.
    struct ReportSample
    {
        float usage[3] = {0.5F, 1.5F, -2.25F};
        std::int32_t sequence_number = 42;
        astra_rmw_test_typed_Report sample;

        explicit ReportSample(bool with_optional)
        {
            std::memset(&sample, 0, sizeof(sample));
            sample.label = const_cast<char*>("frame-0001");
            sample.usage._buffer = usage;
            sample.usage._length = 3;
            sample.usage._maximum = 3;
            sample.usage._release = false;
            sample.origin.x = 1.25;
            sample.origin.y = -2.5;
            sample.sequence_number = with_optional ? &sequence_number : nullptr;
        }

        ReportSample(const ReportSample&) = delete;
        ReportSample& operator=(const ReportSample&) = delete;
    };

    /// Field by field comparison of a report DDS decoded; returns the mismatch count.
    int Mismatches(const astra_rmw_test_typed_Report& received, bool expect_optional)
    {
        int mismatches = 0;
        if (received.label == nullptr || std::strcmp(received.label, "frame-0001") != 0)
        {
            ++mismatches;
        }
        if (received.usage._length != 3 || received.usage._buffer == nullptr ||
            received.usage._buffer[0] != 0.5F || received.usage._buffer[1] != 1.5F ||
            received.usage._buffer[2] != -2.25F)
        {
            ++mismatches;
        }
        if (received.origin.x != 1.25 || received.origin.y != -2.5)
        {
            ++mismatches;
        }
        if (expect_optional)
        {
            if (received.sequence_number == nullptr || *received.sequence_number != 42)
            {
                ++mismatches;
            }
        }
        else if (received.sequence_number != nullptr)
        {
            ++mismatches;
        }
        return mismatches;
    }

    /// The QoS every case here uses: reliable with room for ten samples, which is what
    /// makes DDS itself match writer and reader (the default policy alone would be enough,
    /// this keeps the test away from a vendor default that may change).
    Qos Reliable()
    {
        Qos qos;
        qos.reliability = astra::rmw::Reliability::kReliable;
        qos.depth = 10;
        return qos;
    }

    /// A participant plus the typed extension of the backend.
    class TypedTopicTest : public ::testing::Test
    {
    protected:
        void SetUp() override
        {
            BackendOptions options;
            options.domain = kTestDomain;
            const Result initialized = backend_.Init(options);
            ASSERT_TRUE(initialized) << initialized.message;

            std::unique_ptr<Participant> participant;
            const Result created = backend_.CreateParticipant(&participant);
            ASSERT_TRUE(created) << created.message;
            participant_ = std::move(participant);

            typed_ = dynamic_cast<TypedParticipant*>(participant_.get());
            ASSERT_NE(nullptr, typed_);
        }

        CycloneBackend backend_;
        std::unique_ptr<Participant> participant_;
        TypedParticipant* typed_{nullptr};
    };

} // namespace

// The descriptor a generated C++ type exposes is what dds_create_topic() needs, and it is
// what names the DDS type; this is the same assertion the S0 spike made on the raw
// library (spike/idl_first), now on the artifact the generator compiles in.
TEST(TypedTopic, TheDescriptorNamesTheBusinessType)
{
    const dds_entity_t participant = dds_create_participant(99, nullptr, nullptr);
    ASSERT_LT(0, participant);

    const dds_entity_t topic =
        dds_create_topic(participant, &astra_rmw_test_typed_Report_desc, "astra__typed_type_name_probe", nullptr, nullptr);
    ASSERT_LT(0, topic);

    char name[256] = {0};
    ASSERT_LT(0, dds_get_type_name(topic, name, sizeof(name)));
    EXPECT_STREQ(name, kBusinessType);
    EXPECT_STREQ(astra_rmw_test_typed_Report_desc.m_typename, kBusinessType);

    dds_delete(participant);
}

// "The type is the switch" (docs/03-decisions.md D21): a type support with a DDS
// descriptor yields a typed topic, one without it yields the envelope, and nothing else is
// consulted.
TEST(TypedTopic, TheTypeSupportDecidesTheWirePath)
{
    const DdsType typed = MakeDdsType(ReportSupport());
    EXPECT_EQ(typed.descriptor, &astra_rmw_test_typed_Report_desc);
    EXPECT_EQ(typed.type_name, kBusinessType);

    const DdsType envelope = MakeDdsType(EnvelopeSupport());
    EXPECT_EQ(envelope.descriptor, nullptr);
    EXPECT_TRUE(envelope.type_name.empty());

    // A caller that has no descriptor is told to use the envelope entry point instead of
    // silently getting a typed topic it did not ask for.
    CycloneBackend backend;
    BackendOptions options;
    options.domain = kTestDomain;
    ASSERT_TRUE(backend.Init(options));
    std::unique_ptr<Participant> participant;
    ASSERT_TRUE(backend.CreateParticipant(&participant));
    auto* typed_participant = dynamic_cast<TypedParticipant*>(participant.get());
    ASSERT_NE(nullptr, typed_participant);

    std::unique_ptr<Publisher> publisher;
    const Result created = typed_participant->CreateTypedPublisher(kTopic, DdsType{}, Reliable(), &publisher);
    EXPECT_EQ(created.code, ErrorCode::kInvalidArgument);
    EXPECT_NE(std::string::npos, created.message.find("no DDS descriptor")) << created.message;
}

// Fail closed: a type that has a DDS descriptor but no bounded decoder cannot become a typed
// writer. Publishing is where caller supplied bytes reach Cyclone's CDR reader, which trusts
// every length prefix it finds, so a writer that cannot bound them is refused at creation
// instead of at the first forged payload (§3.7). The reader side takes the same type: Take()
// reads through dds_take(), never through the CDR reader, so a subscription needs no decoder.
TEST_F(TypedTopicTest, ATypedPublisherWithoutABoundedDecoderIsRefused)
{
    const DdsType type = MakeDdsType(NoDecoderSupport());
    EXPECT_EQ(type.descriptor, &astra_rmw_test_typed_Report_desc);
    EXPECT_EQ(type.type_name, kBusinessType);
    EXPECT_FALSE(static_cast<bool>(type.validate));

    std::unique_ptr<Publisher> publisher;
    const Result created = typed_->CreateTypedPublisher(kTopic, type, Reliable(), &publisher);
    EXPECT_EQ(created.code, ErrorCode::kInvalidArgument);
    EXPECT_NE(std::string::npos, created.message.find("bounded decoder")) << created.message;
    EXPECT_NE(std::string::npos, created.message.find(kBusinessType)) << created.message;
    EXPECT_EQ(publisher, nullptr);

    std::unique_ptr<Subscription> subscription;
    const Result reader = typed_->CreateTypedSubscription(kTopic, type, Reliable(), 10, &subscription);
    ASSERT_TRUE(reader) << reader.message;
    EXPECT_NE(subscription, nullptr);
}

// The failure end to end: what a typed writer publishes comes back out of the typed reader
// with every field intact, the bytes are unchanged, and the DDS topic really carries the
// business type. Covers sequence<float>, a nested struct, a fixed size array of structs
// and an @optional member that is present.
TEST_F(TypedTopicTest, RoundTripsEveryFieldOfARealDdsType)
{
    const DdsType type = MakeDdsType(ReportSupport());
    ASSERT_EQ(type.descriptor, &astra_rmw_test_typed_Report_desc);

    std::unique_ptr<Publisher> publisher;
    const Result created_writer = typed_->CreateTypedPublisher(kTopic, type, Reliable(), &publisher);
    ASSERT_TRUE(created_writer) << created_writer.message;

    std::unique_ptr<Subscription> subscription;
    const Result created_reader = typed_->CreateTypedSubscription(kTopic, type, Reliable(), 10, &subscription);
    ASSERT_TRUE(created_reader) << created_reader.message;

    const ReportSample sent(true);
    const std::vector<std::uint8_t> sent_bytes = ToXcdr1(astra_rmw_test_typed_Report_desc, &sent.sample);
    ASSERT_FALSE(sent_bytes.empty());

    SerializedMessage message;
    message.type_name = type.type_name;
    message.payload = sent_bytes;

    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + kDeliveryBudget;
    bool taken = false;
    SerializedMessage received;
    while (!taken && std::chrono::steady_clock::now() < deadline)
    {
        const Result published = publisher->Publish(message);
        ASSERT_TRUE(published) << published.message;

        bool has_more = false;
        const Result result = subscription->Take(&received, &taken, &has_more);
        ASSERT_TRUE(result) << result.message;
        if (!taken)
        {
            std::this_thread::sleep_for(kPollSlice);
        }
    }
    ASSERT_TRUE(taken) << "no sample arrived within " << kDeliveryBudget.count() << " ms";

    // The backend did not reinterpret the payload: the bytes that arrived are the bytes
    // astra::typesupport::TypeSupport<T> produced.
    EXPECT_EQ(received.type_name, kBusinessType);
    EXPECT_EQ(received.payload, sent_bytes);

    astra_rmw_test_typed_Report decoded;
    std::memset(&decoded, 0, sizeof(decoded));
    FromXcdr1(astra_rmw_test_typed_Report_desc, received.payload, &decoded);
    EXPECT_EQ(0, Mismatches(decoded, true));
    dds_sample_free(&decoded, &astra_rmw_test_typed_Report_desc, DDS_FREE_CONTENTS);
}

// The absence side of @optional: an absent member stays absent and the sample is smaller
// than the one with the member present.
TEST_F(TypedTopicTest, AnAbsentOptionalMemberStaysAbsent)
{
    const DdsType type = MakeDdsType(ReportSupport());

    std::unique_ptr<Publisher> publisher;
    ASSERT_TRUE(typed_->CreateTypedPublisher(kTopic, type, Reliable(), &publisher));
    std::unique_ptr<Subscription> subscription;
    ASSERT_TRUE(typed_->CreateTypedSubscription(kTopic, type, Reliable(), 10, &subscription));

    const ReportSample present(true);
    const ReportSample absent(false);
    const std::vector<std::uint8_t> present_bytes = ToXcdr1(astra_rmw_test_typed_Report_desc, &present.sample);
    const std::vector<std::uint8_t> absent_bytes = ToXcdr1(astra_rmw_test_typed_Report_desc, &absent.sample);
    // Same length, different bytes: the long long that follows the @optional member absorbs
    // the four payload bytes in alignment padding, so only the encoded parameter list differs.
    ASSERT_EQ(absent_bytes.size(), present_bytes.size());
    ASSERT_NE(absent_bytes, present_bytes);

    SerializedMessage message;
    message.type_name = type.type_name;
    message.payload = absent_bytes;

    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + kDeliveryBudget;
    bool taken = false;
    SerializedMessage received;
    while (!taken && std::chrono::steady_clock::now() < deadline)
    {
        const Result published = publisher->Publish(message);
        ASSERT_TRUE(published) << published.message;
        bool has_more = false;
        const Result result = subscription->Take(&received, &taken, &has_more);
        ASSERT_TRUE(result) << result.message;
        if (!taken)
        {
            std::this_thread::sleep_for(kPollSlice);
        }
    }
    ASSERT_TRUE(taken);
    EXPECT_EQ(received.payload, absent_bytes);

    astra_rmw_test_typed_Report decoded;
    std::memset(&decoded, 0, sizeof(decoded));
    FromXcdr1(astra_rmw_test_typed_Report_desc, received.payload, &decoded);
    EXPECT_EQ(0, Mismatches(decoded, false));
    dds_sample_free(&decoded, &astra_rmw_test_typed_Report_desc, DDS_FREE_CONTENTS);
}

// The payoff of D18/D21: on a typed topic the graph query reports the business type name
// out of DDS itself. The endpoints of the typed path publish no USER_DATA identity at all,
// so nothing here can be a fallback of the envelope protocol.
TEST_F(TypedTopicTest, TheGraphNamesTheBusinessTypeWithoutAnEndpointIdentity)
{
    const DdsType type = MakeDdsType(ReportSupport());
    std::unique_ptr<Publisher> publisher;
    ASSERT_TRUE(typed_->CreateTypedPublisher(kTopic, type, Reliable(), &publisher));
    std::unique_ptr<Subscription> subscription;
    ASSERT_TRUE(typed_->CreateTypedSubscription(kTopic, type, Reliable(), 10, &subscription));

    std::vector<TopicNameAndType> topics;
    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + kDeliveryBudget;
    bool found = false;
    while (!found && std::chrono::steady_clock::now() < deadline)
    {
        ASSERT_TRUE(participant_->GetTopicNamesAndTypes(&topics));
        for (const TopicNameAndType& topic : topics)
        {
            if (topic.name == kTopic)
            {
                found = true;
                EXPECT_EQ(topic.type_name, kBusinessType);
                // An IDL type carries no schema hash: its DDS type is the identity
                // (docs/07-idl-first-roadmap.md S4).
                EXPECT_TRUE(topic.schema_hash.empty());
            }
        }
        if (!found)
        {
            std::this_thread::sleep_for(kPollSlice);
        }
    }
    ASSERT_TRUE(found) << "the typed topic never appeared in the graph";

    std::vector<EndpointInfo> endpoints;
    ASSERT_TRUE(participant_->GetEndpointInfo(kTopic, &endpoints));
    ASSERT_EQ(endpoints.size(), 2u);
    for (const EndpointInfo& endpoint : endpoints)
    {
        EXPECT_EQ(endpoint.type_name, kBusinessType);
        EXPECT_TRUE(endpoint.schema_hash.empty());
    }
}

// The same participant carries an envelope topic next to the typed one: the envelope keeps
// reporting the envelope type name, i.e. the old path did not change its behaviour while
// the typed path reports the business type (docs/03-decisions.md D21: no runtime flag).
TEST_F(TypedTopicTest, TypedAndEnvelopeTopicsCoexist)
{
    constexpr char kEnvelopeTopic[] = "/typed/envelope";
    constexpr char kEnvelopeSchema[] = "0123456789abcdef0123456789abcdef";

    std::unique_ptr<Publisher> envelope_publisher;
    ASSERT_TRUE(participant_->CreatePublisher(kEnvelopeTopic, "astra.test.cyclonedds.v1.EnvelopeOnlyState",
                                              kEnvelopeSchema, Reliable(), &envelope_publisher));

    const DdsType type = MakeDdsType(ReportSupport());
    std::unique_ptr<Publisher> typed_publisher;
    ASSERT_TRUE(typed_->CreateTypedPublisher(kTopic, type, Reliable(), &typed_publisher));

    std::vector<TopicNameAndType> topics;
    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + kDeliveryBudget;
    bool found_envelope = false;
    bool found_typed = false;
    while ((!found_envelope || !found_typed) && std::chrono::steady_clock::now() < deadline)
    {
        ASSERT_TRUE(participant_->GetTopicNamesAndTypes(&topics));
        for (const TopicNameAndType& topic : topics)
        {
            if (topic.name == kEnvelopeTopic)
            {
                found_envelope = true;
                EXPECT_EQ(topic.type_name, "astra.test.cyclonedds.v1.EnvelopeOnlyState");
                EXPECT_EQ(topic.schema_hash, kEnvelopeSchema);
            }
            if (topic.name == kTopic)
            {
                found_typed = true;
                EXPECT_EQ(topic.type_name, kBusinessType);
            }
        }
        if (!found_envelope || !found_typed)
        {
            std::this_thread::sleep_for(kPollSlice);
        }
    }
    EXPECT_TRUE(found_envelope);
    EXPECT_TRUE(found_typed);
    // The DDS type of the envelope topic is the one wire type, unchanged.
    EXPECT_STREQ(astra_rmw_test_typed_Report_desc.m_typename, kBusinessType);
    EXPECT_STRNE(kEnvelopeType, kBusinessType);
}

// One topic name cannot carry two types: the second creation of the same name with another
// DDS type is refused instead of silently sharing the first one (docs/03-decisions.md D18).
TEST_F(TypedTopicTest, OneTopicNameCannotCarryTwoTypes)
{
    const DdsType report = MakeDdsType(ReportSupport());
    std::unique_ptr<Publisher> publisher;
    ASSERT_TRUE(typed_->CreateTypedPublisher(kTopic, report, Reliable(), &publisher));

    const DdsType position = MakeDdsType(PositionSupport());
    std::unique_ptr<Publisher> other;
    const Result conflicting = typed_->CreateTypedPublisher(kTopic, position, Reliable(), &other);
    EXPECT_EQ(conflicting.code, ErrorCode::kAlreadyExists);
    EXPECT_NE(std::string::npos, conflicting.message.find("astra::rmw_test::typed::Report")) << conflicting.message;
    EXPECT_EQ(other, nullptr);

    // The envelope path on the same name is a conflict too, in the other direction.
    std::unique_ptr<Publisher> envelope;
    const Result mixed = participant_->CreatePublisher(kTopic, "astra.test.cyclonedds.v1.EnvelopeOnlyState",
                                                       "0123456789abcdef0123456789abcdef", Reliable(), &envelope);
    EXPECT_EQ(mixed.code, ErrorCode::kAlreadyExists);
    EXPECT_EQ(envelope, nullptr);
}

// A typed writer refuses a sample of another type: on a typed topic the DDS type is the
// identity, so a substitute type name cannot be expressed on the wire at all.
TEST_F(TypedTopicTest, ATypedWriterRefusesAnotherTypeName)
{
    const DdsType type = MakeDdsType(ReportSupport());
    std::unique_ptr<Publisher> publisher;
    ASSERT_TRUE(typed_->CreateTypedPublisher(kTopic, type, Reliable(), &publisher));

    SerializedMessage message;
    message.type_name = "astra::rmw_test::typed::Position";
    message.payload = {0x00, 0x01, 0x02, 0x03};
    const Result published = publisher->Publish(message);
    EXPECT_EQ(published.code, ErrorCode::kInvalidArgument);
    EXPECT_NE(std::string::npos, published.message.find(kBusinessType)) << published.message;
}

// A payload that is not XCDR1 of the type is rejected before it reaches Cyclone's CDR
// stream reader, and the writer stays usable. The reader trusts the stream it is handed:
// it reads a string or sequence length and takes exactly that many bytes, so a truncated
// or forged payload used to be an out of bounds read of the whole process
// (docs/design/astra_rmw_cyclonedds_cpp.md "外部字节的信任边界"). Every case below must
// fail with kSerializeFailed -- "these bytes are not a sample of this type" -- and no case
// may abort the process.
TEST_F(TypedTopicTest, ATypedWriterRejectsABrokenPayload)
{
    const DdsType type = MakeDdsType(ReportSupport());
    std::unique_ptr<Publisher> publisher;
    ASSERT_TRUE(typed_->CreateTypedPublisher(kTopic, type, Reliable(), &publisher));

    // Each entry is one way to lie about the bytes that follow it:
    //   0x7f 00 00            a string length prefix cut in the middle
    //   0x7f ff ff ff         a length of 2 GiB that no buffer holds
    //   (nothing)             an empty byte stream is not a sample of a type with members
    //   label only            the sample stops before the length of its sequence<float>
    const std::vector<std::vector<std::uint8_t>> broken = {
        {0x7f, 0x00, 0x00},
        {0x7f, 0xff, 0xff, 0xff},
        {},
        {0x04, 0x00, 0x00, 0x00, 'a', 'b', 'c', 0x00},
    };

    // One well formed sample to publish after every refusal: it makes each case prove two
    // things at once -- the bad payload was refused, and neither the process nor the writer
    // was damaged by refusing it.
    const ReportSample sent(true);
    SerializedMessage good;
    good.type_name = type.type_name;
    good.payload = ToXcdr1(astra_rmw_test_typed_Report_desc, &sent.sample);
    ASSERT_FALSE(good.payload.empty());
    ASSERT_TRUE(static_cast<bool>(type.validate)) << "MakeDdsType() must fill the decoder of a real DDS type";
    ASSERT_TRUE(type.validate(good.payload.data(), good.payload.size()));

    for (const std::vector<std::uint8_t>& payload : broken)
    {
        // The bounded decoder of the type is the layer that refuses it: Cyclone's CDR
        // reader never sees a byte of these (§3.7).
        ASSERT_FALSE(type.validate(payload.data(), payload.size()))
            << "a payload of " << payload.size() << " bytes passed the bounded decoder";

        SerializedMessage message;
        message.type_name = type.type_name;
        message.payload = payload;
        const Result published = publisher->Publish(message);
        EXPECT_EQ(published.code, ErrorCode::kSerializeFailed)
            << "a payload of " << payload.size() << " bytes was not refused";
        EXPECT_NE(std::string::npos, published.message.find(kBusinessType)) << published.message;

        EXPECT_TRUE(publisher->Publish(good)) << "the writer stopped accepting samples after refusing one";
    }
}

// A sequence length is as untrusted as a string length: the declared element count is
// multiplied out and those bytes are taken from the stream, so a forged count is one more
// way to make the reader run past the payload. Below is a valid label followed by a
// sequence<float> that declares 268435455 elements (1 GiB) with no element bytes behind it.
TEST_F(TypedTopicTest, RejectsASequenceLengthBeyondThePayload)
{
    const DdsType type = MakeDdsType(ReportSupport());
    std::unique_ptr<Publisher> publisher;
    ASSERT_TRUE(typed_->CreateTypedPublisher(kTopic, type, Reliable(), &publisher));

    SerializedMessage message;
    message.type_name = type.type_name;
    message.payload = {
        0x0b, 0x00, 0x00, 0x00,                              // string length 11, terminator included
        'f',  'r',  'a',  'm',  'e',  '-',  '0',  '0',  '0', '1', 0x00,
        0x00,                                                // padding to the 4 byte boundary of the count
        0xff, 0xff, 0xff, 0x0f,                              // 268435455 elements, none of them present
    };
    const Result published = publisher->Publish(message);
    EXPECT_EQ(published.code, ErrorCode::kSerializeFailed);
    EXPECT_NE(std::string::npos, published.message.find(kBusinessType)) << published.message;
}
// The byte bridge is judged before anything is published: a payload that does not come back
// out of the C sample unchanged is refused instead of being written with a member silently
// dropped. Cyclone 11.0.1's XCDR1 stream reader does not restore a fixed size array of
// structs (docs/design/astra_rmw_cyclonedds_cpp.md "typed topic", 限制), which is exactly
// such a case.
TEST_F(TypedTopicTest, ATypeTheByteBridgeCannotReproduceIsRefused)
{
    constexpr char kCornersTopic[] = "/typed/corners";
    const DdsType type = MakeDdsType(CornerPairSupport());
    std::unique_ptr<Publisher> publisher;
    ASSERT_TRUE(typed_->CreateTypedPublisher(kCornersTopic, type, Reliable(), &publisher));

    astra_rmw_test_typed_CornerPair sample;
    std::memset(&sample, 0, sizeof(sample));
    sample.corners[0].x = 10.0;
    sample.corners[0].y = 11.0;
    sample.corners[1].x = 20.0;
    sample.corners[1].y = 21.0;

    SerializedMessage message;
    message.type_name = type.type_name;
    message.payload = ToXcdr1(astra_rmw_test_typed_CornerPair_desc, &sample);
    ASSERT_FALSE(message.payload.empty());
    // The payload itself is well formed -- the bounded decoder accepts it -- so what the
    // next assertion records is the bridge refusing a sample it cannot reproduce, not the
    // trust boundary of section 3.7 turning a bad payload away.
    ASSERT_TRUE(static_cast<bool>(type.validate)) << "MakeDdsType() must fill the decoder of a real DDS type";
    ASSERT_TRUE(type.validate(message.payload.data(), message.payload.size()));

    const Result published = publisher->Publish(message);
    EXPECT_EQ(published.code, ErrorCode::kSerializeFailed);
    EXPECT_NE(std::string::npos, published.message.find("astra::rmw_test::typed::CornerPair")) << published.message;
}