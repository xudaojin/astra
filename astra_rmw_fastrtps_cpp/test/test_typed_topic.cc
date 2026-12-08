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
// The typed topic path of this backend (docs/design/astra_rmw_fastrtps_cpp.md "typed
// topic"): a topic whose DDS type is the business type instead of the envelope, carrying
// the XCDR1 bytes astra::typesupport::TypeSupport<T> produces.
//
// The fixture is the generated type of test/idl/typed_topic.idl, i.e. the real shape of
// the IDL path: the C++ struct, the schema table the encoder reads and the idlc descriptor
// the Cyclone backend would register for the same .idl. What is asserted here is the
// backend half: the registered DDS type name, the byte copy Fast DDS performs, and what
// discovery and the graph show.

#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <fastdds/dds/domain/DomainParticipant.hpp>
#include <fastdds/dds/domain/DomainParticipantFactory.hpp>
#include <fastdds/dds/domain/DomainParticipantListener.hpp>
#include <fastdds/dds/domain/qos/DomainParticipantQos.hpp>
#include <fastdds/rtps/builtin/data/ReaderProxyData.h>
#include <fastdds/rtps/builtin/data/WriterProxyData.h>
#include <fastdds/rtps/reader/ReaderDiscoveryInfo.h>
#include <fastdds/rtps/writer/WriterDiscoveryInfo.h>

#include "astra/rmw_fastrtps/detail/backend.hpp"
#include "astra/rmw_fastrtps/detail/schema_topic_data_type.hpp"
#include "astra/rmw_fastrtps/detail/topic_naming.hpp"
#include "astra/rmw/participant.hpp"
#include "astra/rmw/publisher.hpp"
#include "astra/rmw/qos.hpp"
#include "astra/rmw/subscription.hpp"
#include "astra/rmw/types.hpp"
#include "astra/typesupport/idl_type_support.hpp"
#include "astra/rmw_test/fd/report.hpp"

namespace
{

    using astra::rmw::BackendOptions;
    using astra::rmw::EndpointCounts;
    using astra::rmw::EndpointInfo;
    using astra::rmw::ErrorCode;
    using astra::rmw::Participant;
    using astra::rmw::Publisher;
    using astra::rmw::Qos;
    using astra::rmw::Result;
    using astra::rmw::SerializedMessage;
    using astra::rmw::Subscription;
    using astra::rmw::TopicNameAndType;
    using astra::rmw::fastrtps::DdsType;
    using astra::rmw::fastrtps::FastddsBackend;
    using astra::rmw::fastrtps::MakeDdsType;
    using astra::rmw::fastrtps::TypedParticipant;

    using Report = astra::rmw_test::fd::Report;

    constexpr char kTestDomain[] = "95";
    constexpr char kTopic[] = "/typed/report";
    constexpr char kBusinessType[] = "astra::rmw_test::fd::Report";
    /// The DDS type of the envelope protocol: what a topic of the old path reports.
    constexpr char kEnvelopeType[] = "astra::dds::WireMessage";
    constexpr char kEnvelopeTopic[] = "/typed/envelope";
    constexpr char kEnvelopeBusinessType[] = "astra.test.fastrtps.v1.EnvelopeOnlyState";
    constexpr char kEnvelopeSchemaHash[] = "0123456789abcdef0123456789abcdef";

    constexpr std::chrono::milliseconds kDeliveryBudget(3000);
    constexpr std::chrono::milliseconds kPollSlice(20);

    /// The type support of the fixture type the way a caller holds it: the generated alias
    /// of the IDL path (astra_typesupport).
    astra::typesupport::TypeSupport<Report> ReportSupport() { return astra::typesupport::TypeSupport<Report>(); }

    /// A type support of the envelope path: no schema table, so no DDS type.
    struct EnvelopeSupport
    {
        const char* TypeName() const { return kEnvelopeBusinessType; }
        const char* SchemaHash() const { return kEnvelopeSchemaHash; }
    };

    /// QoS of every case here: reliable with room for ten samples, which is what makes DDS
    /// itself match writer and reader.
    Qos Reliable()
    {
        Qos qos;
        qos.reliability = astra::rmw::Reliability::kReliable;
        qos.depth = 10;
        return qos;
    }

    /// One report with every construct filled: a string, a sequence<float> of three
    /// elements, a present @optional member and a nested struct.
    Report MakeReport(bool with_optional)
    {
        Report report;
        report.label = "frame-0001";
        report.usage = {0.5F, 1.5F, -2.25F};
        report.origin.x = 1.25;
        report.origin.y = -2.5;
        if (with_optional)
        {
            report.sequence_number = 42;
        }
        return report;
    }

    /// Field by field comparison; returns the mismatch count.
    int Mismatches(const Report& received, bool expect_optional)
    {
        int mismatches = 0;
        if (received.label != "frame-0001")
        {
            ++mismatches;
        }
        if (received.usage != std::vector<float>({0.5F, 1.5F, -2.25F}))
        {
            ++mismatches;
        }
        if (received.origin.x != 1.25 || received.origin.y != -2.5)
        {
            ++mismatches;
        }
        if (expect_optional)
        {
            if (!received.sequence_number.has_value() || *received.sequence_number != 42)
            {
                ++mismatches;
            }
        }
        else if (received.sequence_number.has_value())
        {
            ++mismatches;
        }
        return mismatches;
    }

    /// SerializedMessage carrying @p report as the XCDR1 bytes of the fixture type.
    SerializedMessage Encode(const std::string& type_name, const Report& report)
    {
        SerializedMessage message;
        message.type_name = type_name;
        EXPECT_TRUE(ReportSupport().Serialize(report, &message.payload));
        return message;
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

        void TearDown() override { static_cast<void>(backend_.Shutdown()); }

        FastddsBackend backend_;
        std::unique_ptr<Participant> participant_;
        TypedParticipant* typed_{nullptr};
    };

} // namespace

// The switch is the type support: an IDL type carries its schema table and therefore a DDS
// type name and a size bound; everything else stays on the envelope
// (docs/03-decisions.md D18/D21, no runtime flag).
TEST(TypedTopic, TheTypeSupportDecidesTheWirePath)
{
    const DdsType typed = MakeDdsType(ReportSupport());
    EXPECT_EQ(typed.type_name, kBusinessType);
    // The bound is derived from the schema table, representation header included.
    EXPECT_GT(typed.max_serialized_size, 0u);
    EXPECT_GE(typed.max_serialized_size, 4u + sizeof(double) + sizeof(double));

    const DdsType envelope = MakeDdsType(EnvelopeSupport());
    EXPECT_TRUE(envelope.type_name.empty());
    EXPECT_EQ(envelope.max_serialized_size, 0u);
}

TEST_F(TypedTopicTest, RoundTripsEveryFieldOfARealDdsType)
{
    const DdsType type = MakeDdsType(ReportSupport());
    ASSERT_EQ(type.type_name, kBusinessType);

    std::unique_ptr<Publisher> publisher;
    const Result created_writer = typed_->CreateTypedPublisher(kTopic, type, Reliable(), &publisher);
    ASSERT_TRUE(created_writer) << created_writer.message;

    std::unique_ptr<Subscription> subscription;
    const Result created_reader = typed_->CreateTypedSubscription(kTopic, type, Reliable(), 10, &subscription);
    ASSERT_TRUE(created_reader) << created_reader.message;

    const SerializedMessage sent = Encode(type.type_name, MakeReport(true));
    ASSERT_FALSE(sent.payload.empty());

    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + kDeliveryBudget;
    bool taken = false;
    SerializedMessage received;
    while (!taken && std::chrono::steady_clock::now() < deadline)
    {
        const Result published = publisher->Publish(sent);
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
    // astra::typesupport::TypeSupport<T> produced, and no envelope was added.
    EXPECT_EQ(received.type_name, kBusinessType);
    EXPECT_TRUE(received.schema_hash.empty());
    EXPECT_EQ(received.payload, sent.payload);

    Report decoded;
    ASSERT_TRUE(ReportSupport().Deserialize(received.payload.data(), received.payload.size(), &decoded));
    EXPECT_EQ(0, Mismatches(decoded, true));
}

// The absence side of @optional: an absent member stays absent.
TEST_F(TypedTopicTest, AnAbsentOptionalMemberStaysAbsent)
{
    const DdsType type = MakeDdsType(ReportSupport());
    std::unique_ptr<Publisher> publisher;
    ASSERT_TRUE(typed_->CreateTypedPublisher(kTopic, type, Reliable(), &publisher));
    std::unique_ptr<Subscription> subscription;
    ASSERT_TRUE(typed_->CreateTypedSubscription(kTopic, type, Reliable(), 10, &subscription));

    const SerializedMessage sent = Encode(type.type_name, MakeReport(false));

    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + kDeliveryBudget;
    bool taken = false;
    SerializedMessage received;
    while (!taken && std::chrono::steady_clock::now() < deadline)
    {
        ASSERT_TRUE(publisher->Publish(sent));
        bool has_more = false;
        const Result result = subscription->Take(&received, &taken, &has_more);
        ASSERT_TRUE(result) << result.message;
        if (!taken)
        {
            std::this_thread::sleep_for(kPollSlice);
        }
    }
    ASSERT_TRUE(taken);
    EXPECT_EQ(received.payload, sent.payload);

    Report decoded;
    ASSERT_TRUE(ReportSupport().Deserialize(received.payload.data(), received.payload.size(), &decoded));
    EXPECT_EQ(0, Mismatches(decoded, false));
}

// The payoff of D18/D21: the graph names the business type out of DDS itself, and it can,
// because the DDS type of the topic IS the business type.
TEST_F(TypedTopicTest, TheGraphNamesTheBusinessType)
{
    const DdsType type = MakeDdsType(ReportSupport());
    std::unique_ptr<Publisher> publisher;
    ASSERT_TRUE(typed_->CreateTypedPublisher(kTopic, type, Reliable(), &publisher));
    std::unique_ptr<Subscription> subscription;
    ASSERT_TRUE(typed_->CreateTypedSubscription(kTopic, type, Reliable(), 10, &subscription));

    std::vector<TopicNameAndType> topics;
    ASSERT_TRUE(participant_->GetTopicNamesAndTypes(&topics));
    bool found = false;
    for (const TopicNameAndType& topic : topics)
    {
        if (topic.name == kTopic)
        {
            found = true;
            EXPECT_EQ(topic.type_name, kBusinessType);
            // An IDL type carries no schema hash: its DDS type is the identity.
            EXPECT_TRUE(topic.schema_hash.empty());
        }
    }
    EXPECT_TRUE(found) << "the typed topic never appeared in the graph";

    std::vector<EndpointInfo> endpoints;
    ASSERT_TRUE(participant_->GetEndpointInfo(kTopic, &endpoints));
    ASSERT_EQ(endpoints.size(), 2u);
    for (const EndpointInfo& endpoint : endpoints)
    {
        EXPECT_EQ(endpoint.type_name, kBusinessType);
        EXPECT_TRUE(endpoint.schema_hash.empty());
    }

    EndpointCounts counts;
    ASSERT_TRUE(participant_->CountEndpoints(kTopic, &counts));
    EXPECT_EQ(counts.publishers, 1u);
    EXPECT_EQ(counts.subscribers, 1u);
}

// The same participant carries an envelope topic next to the typed one: the envelope keeps
// reporting the envelope type name and its USER_DATA identity, i.e. the old path did not
// change while the typed path reports the business type.
TEST_F(TypedTopicTest, TypedAndEnvelopeTopicsCoexist)
{
    std::unique_ptr<Publisher> envelope_publisher;
    ASSERT_TRUE(participant_->CreatePublisher(kEnvelopeTopic, kEnvelopeBusinessType, kEnvelopeSchemaHash, Reliable(),
                                              &envelope_publisher));

    const DdsType type = MakeDdsType(ReportSupport());
    std::unique_ptr<Publisher> typed_publisher;
    ASSERT_TRUE(typed_->CreateTypedPublisher(kTopic, type, Reliable(), &typed_publisher));

    std::vector<TopicNameAndType> topics;
    ASSERT_TRUE(participant_->GetTopicNamesAndTypes(&topics));
    bool found_envelope = false;
    bool found_typed = false;
    for (const TopicNameAndType& topic : topics)
    {
        if (topic.name == kEnvelopeTopic)
        {
            found_envelope = true;
            EXPECT_EQ(topic.type_name, kEnvelopeBusinessType);
            EXPECT_EQ(topic.schema_hash, kEnvelopeSchemaHash);
        }
        if (topic.name == kTopic)
        {
            found_typed = true;
            EXPECT_EQ(topic.type_name, kBusinessType);
        }
    }
    EXPECT_TRUE(found_envelope);
    EXPECT_TRUE(found_typed);
    EXPECT_STRNE(kEnvelopeType, kBusinessType);

    // The envelope round trip of the old path still works on this same participant.
    std::unique_ptr<Subscription> envelope_subscription;
    ASSERT_TRUE(participant_->CreateSubscription(kEnvelopeTopic, kEnvelopeBusinessType, kEnvelopeSchemaHash,
                                                 Reliable(), 10, &envelope_subscription));
    SerializedMessage message;
    message.type_name = kEnvelopeBusinessType;
    message.schema_hash = kEnvelopeSchemaHash;
    message.payload = {1, 2, 3, 4};
    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + kDeliveryBudget;
    bool taken = false;
    SerializedMessage received;
    while (!taken && std::chrono::steady_clock::now() < deadline)
    {
        ASSERT_TRUE(envelope_publisher->Publish(message));
        bool has_more = false;
        ASSERT_TRUE(envelope_subscription->Take(&received, &taken, &has_more));
        if (!taken)
        {
            std::this_thread::sleep_for(kPollSlice);
        }
    }
    ASSERT_TRUE(taken) << "the envelope path stopped delivering on a participant that also carries a typed topic";
    EXPECT_EQ(received.type_name, kEnvelopeBusinessType);
    EXPECT_EQ(received.schema_hash, kEnvelopeSchemaHash);
    EXPECT_EQ(received.payload, message.payload);
}

// One topic name cannot carry two types: the second creation under the same name is refused
// instead of silently sharing the first (docs/03-decisions.md D18), in both directions.
TEST_F(TypedTopicTest, OneTopicNameCannotCarryTwoTypes)
{
    const DdsType report = MakeDdsType(ReportSupport());
    std::unique_ptr<Publisher> publisher;
    ASSERT_TRUE(typed_->CreateTypedPublisher(kTopic, report, Reliable(), &publisher));

    // Another DDS type under the same topic name: the same name cannot host it.
    const DdsType other{"astra::rmw_test::fd::Position", report.max_serialized_size};
    std::unique_ptr<Publisher> conflicting;
    const Result refused = typed_->CreateTypedPublisher(kTopic, other, Reliable(), &conflicting);
    EXPECT_EQ(refused.code, ErrorCode::kAlreadyExists);
    EXPECT_NE(std::string::npos, refused.message.find(kBusinessType)) << refused.message;
    EXPECT_EQ(conflicting, nullptr);

    // A DDS type name registered with a different size bound is a conflict as well: two
    // schema tables cannot hide behind one DDS type name.
    const DdsType widened{kBusinessType, report.max_serialized_size + 64};
    std::unique_ptr<Publisher> widened_publisher;
    const Result bound_conflict = typed_->CreateTypedPublisher("/typed/report2", widened, Reliable(),
                                                              &widened_publisher);
    EXPECT_EQ(bound_conflict.code, ErrorCode::kAlreadyExists);
    EXPECT_NE(std::string::npos, bound_conflict.message.find(kBusinessType)) << bound_conflict.message;

    // The envelope path on the same name is a conflict too, in the other direction.
    std::unique_ptr<Publisher> envelope;
    const Result mixed = participant_->CreatePublisher(kTopic, kEnvelopeBusinessType, kEnvelopeSchemaHash, Reliable(),
                                                       &envelope);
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
    message.type_name = "astra::rmw_test::fd::Position";
    message.payload = {0x00, 0x01, 0x02, 0x03};
    const Result published = publisher->Publish(message);
    EXPECT_EQ(published.code, ErrorCode::kInvalidArgument);
    EXPECT_NE(std::string::npos, published.message.find(kBusinessType)) << published.message;
}

// A type support without a schema table has no typed topic; asking for one is an argument
// error, not a silent fallback to the envelope.
TEST_F(TypedTopicTest, ATypeWithoutASchemaTableHasNoTypedTopic)
{
    std::unique_ptr<Publisher> publisher;
    const Result refused = typed_->CreateTypedPublisher(kTopic, DdsType{}, Reliable(), &publisher);
    EXPECT_EQ(refused.code, ErrorCode::kInvalidArgument);
    EXPECT_EQ(publisher, nullptr);

    std::unique_ptr<Subscription> subscription;
    const Result refused_subscription = typed_->CreateTypedSubscription(kTopic, DdsType{}, Reliable(), 10,
                                                                       &subscription);
    EXPECT_EQ(refused_subscription.code, ErrorCode::kInvalidArgument);
    EXPECT_EQ(subscription, nullptr);
}

namespace
{

    /// What discovery told a raw Fast DDS participant about one endpoint.
    struct ObservedEndpoint
    {
        std::string dds_topic;
        std::string dds_type_name;
        std::size_t user_data_size{0};
    };

    /// A participant that only listens: it reports the DDS type name and the USER_DATA size
    /// of every endpoint it discovers, i.e. exactly what a peer reads out of discovery.
    class DiscoveryProbe final : public eprosima::fastdds::dds::DomainParticipantListener
    {
    public:
        explicit DiscoveryProbe(std::string topic_prefix) : topic_prefix_(std::move(topic_prefix)) {}

        void on_publisher_discovery(eprosima::fastdds::dds::DomainParticipant* participant,
                                    eprosima::fastrtps::rtps::WriterDiscoveryInfo&& info) override
        {
            static_cast<void>(participant);
            switch (info.status)
            {
            case eprosima::fastrtps::rtps::WriterDiscoveryInfo::DISCOVERED_WRITER:
                Record(info.info.topicName().to_string(), info.info.typeName().to_string(),
                       info.info.m_qos.m_userData.size());
                break;
            default:
                break;
            }
        }

        void on_subscriber_discovery(eprosima::fastdds::dds::DomainParticipant* participant,
                                     eprosima::fastrtps::rtps::ReaderDiscoveryInfo&& info) override
        {
            static_cast<void>(participant);
            switch (info.status)
            {
            case eprosima::fastrtps::rtps::ReaderDiscoveryInfo::DISCOVERED_READER:
                Record(info.info.topicName().to_string(), info.info.typeName().to_string(),
                       info.info.m_qos.m_userData.size());
                break;
            default:
                break;
            }
        }

        /// Every endpoint of a topic whose DDS name carries @p name, empty when none did.
        std::vector<ObservedEndpoint> Endpoints(const std::string& name) const
        {
            std::lock_guard<std::mutex> lock(mutex_);
            std::vector<ObservedEndpoint> out;
            for (const auto& entry : endpoints_)
            {
                if (entry.dds_topic.find(name) != std::string::npos)
                {
                    out.push_back(entry);
                }
            }
            return out;
        }

    private:
        void Record(const std::string& dds_topic, const std::string& dds_type_name, std::size_t user_data_size)
        {
            if (dds_topic.compare(0, topic_prefix_.size(), topic_prefix_) != 0)
            {
                return;
            }
            std::lock_guard<std::mutex> lock(mutex_);
            endpoints_.push_back(ObservedEndpoint{dds_topic, dds_type_name, user_data_size});
        }

        std::string topic_prefix_;
        mutable std::mutex mutex_;
        std::vector<ObservedEndpoint> endpoints_;
    };

} // namespace

// A typed endpoint publishes no USER_DATA at all: what a peer learns is the DDS type name of
// the endpoint, which is the business type name (docs/design "typed topic"). The envelope
// endpoint next to it keeps its USER_DATA identity -- this is the direct, wire level proof
// that the graph above is not reading a substitute identity.
TEST_F(TypedTopicTest, ATypedEndpointPublishesNoUserData)
{
    DiscoveryProbe probe(astra::rmw::fastrtps::kDdsTopicNamePrefix);
    eprosima::fastdds::dds::DomainParticipantQos probe_qos;
    probe_qos.name("typed_topic_discovery_probe");
    eprosima::fastdds::dds::DomainParticipant* raw = eprosima::fastdds::dds::DomainParticipantFactory::get_instance()
                                                         ->create_participant(
                                                             std::atoi(kTestDomain), probe_qos, &probe,
                                                             eprosima::fastdds::dds::StatusMask::none());
    ASSERT_NE(nullptr, raw);

    const DdsType type = MakeDdsType(ReportSupport());
    std::unique_ptr<Publisher> typed_publisher;
    ASSERT_TRUE(typed_->CreateTypedPublisher(kTopic, type, Reliable(), &typed_publisher));
    std::unique_ptr<Publisher> envelope_publisher;
    ASSERT_TRUE(participant_->CreatePublisher(kEnvelopeTopic, kEnvelopeBusinessType, kEnvelopeSchemaHash, Reliable(),
                                              &envelope_publisher));

    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + kDeliveryBudget;
    std::vector<ObservedEndpoint> typed_endpoints;
    std::vector<ObservedEndpoint> envelope_endpoints;
    while ((typed_endpoints.empty() || envelope_endpoints.empty()) &&
           std::chrono::steady_clock::now() < deadline)
    {
        typed_endpoints = probe.Endpoints("typed__report");
        envelope_endpoints = probe.Endpoints("typed__envelope");
        if (typed_endpoints.empty() || envelope_endpoints.empty())
        {
            std::this_thread::sleep_for(kPollSlice);
        }
    }

    static_cast<void>(eprosima::fastdds::dds::DomainParticipantFactory::get_instance()->delete_participant(raw));

    ASSERT_EQ(typed_endpoints.size(), 1u) << "the typed writer was not discovered";
    EXPECT_EQ(typed_endpoints[0].dds_type_name, kBusinessType);
    EXPECT_EQ(typed_endpoints[0].user_data_size, 0u);

    ASSERT_EQ(envelope_endpoints.size(), 1u) << "the envelope writer was not discovered";
    EXPECT_EQ(envelope_endpoints[0].dds_type_name, kEnvelopeType);
    EXPECT_GT(envelope_endpoints[0].user_data_size, 0u);
}
