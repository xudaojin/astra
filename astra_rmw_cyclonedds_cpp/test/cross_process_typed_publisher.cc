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
// Publisher half of the cross process typed topic test (docs/design/astra_rmw_cyclonedds_cpp.md
// "typed topic"): a real DDS type (aos.status.msg.DeviceInfo of examples/idl/status.idl)
// published as the XCDR1 bytes astra_typesupport produces.
//
// The same .idl runs through both build time tools: astra_idl_gen gives the C++ struct and
// the schema table (the bounded decoder this publisher hands to the backend, section 3.7)
// and idlc -l c gives the C struct and the dds_topic_descriptor_t the topic is created
// from. astra_typesupport is a TEST ONLY dependency here: the backend itself neither links
// it nor includes it beyond the schema ABI header (docs/00-system-architecture.md §3).
//
// Usage: cross_process_typed_publisher [count]
// Environment: ASTRA_TEST_DOMAIN (default 73).
//
// Exit codes: 0 every sample was published, 1 bad arguments, 2 backend/participant setup,
// 3 no subscription matched, 4 publish failed.

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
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
#include "astra/rmw/types.hpp"
#include "astra/rmw_cyclonedds/detail/backend.hpp"
#include "astra/rmw_cyclonedds/detail/typed_topic.hpp"
#include "astra/typesupport/idl_type_support.hpp"
#include "aos_status_msg_DeviceInfo.hpp"
#include "status.h"

namespace
{

    using astra::rmw::BackendOptions;
    using astra::rmw::Participant;
    using astra::rmw::Publisher;
    using astra::rmw::Qos;
    using astra::rmw::Result;
    using astra::rmw::SerializedMessage;
    using astra::rmw::cyclonedds::CycloneBackend;
    using astra::rmw::cyclonedds::DdsType;
    using astra::rmw::cyclonedds::MakeDdsType;
    using astra::rmw::cyclonedds::TypedParticipant;

    using DeviceInfo = aos::status::msg::DeviceInfo;

    constexpr char kTopic[] = "/typed/device_info";
    constexpr char kDeviceModel[] = "orin-nx";
    constexpr char kMachineId[] = "wt-orin-0001";
    constexpr std::chrono::milliseconds kMatchBudget(10000);
    constexpr std::chrono::milliseconds kPollSlice(20);

    /// The type support of the fixture type as a publisher holds it: the IDL path alias,
    /// whose schema table carries the bounded decoder of section 3.7.
    astra::typesupport::TypeSupport<DeviceInfo> DeviceInfoSupport()
    {
        return astra::typesupport::TypeSupport<DeviceInfo>();
    }

    /// Serializes @p sample with the XCDR1 stream writer of the very descriptor the topic
    /// was created from -- exactly the bytes astra::typesupport::TypeSupport<T>::Serialize()
    /// produces (docs/design/astra_typesupport.md §9.4).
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

} // namespace

int main(int argc, char** argv)
{
    const int count = argc > 1 ? std::atoi(argv[1]) : 5;
    if (count <= 0)
    {
        std::fprintf(stderr, "typed_publisher: the sample count must be positive\n");
        return 1;
    }

    const char* domain = std::getenv("ASTRA_TEST_DOMAIN");
    CycloneBackend backend;
    BackendOptions options;
    options.domain = domain != nullptr ? domain : "73";
    const Result initialized = backend.Init(options);
    if (!initialized)
    {
        std::fprintf(stderr, "typed_publisher: Init failed: %s\n", initialized.message.c_str());
        return 2;
    }
    std::unique_ptr<Participant> participant;
    const Result created = backend.CreateParticipant(&participant);
    if (!created)
    {
        std::fprintf(stderr, "typed_publisher: CreateParticipant failed: %s\n", created.message.c_str());
        return 2;
    }
    TypedParticipant* typed = dynamic_cast<TypedParticipant*>(participant.get());
    if (typed == nullptr)
    {
        std::fprintf(stderr, "typed_publisher: the participant has no typed extension\n");
        return 2;
    }

    Qos qos;
    qos.reliability = astra::rmw::Reliability::kReliable;
    qos.depth = 10;

    const DdsType type = MakeDdsType(DeviceInfoSupport());
    if (!type.validate)
    {
        std::fprintf(stderr, "typed_publisher: the type support offers no bounded decoder\n");
        return 2;
    }
    std::unique_ptr<Publisher> publisher;
    const Result writer = typed->CreateTypedPublisher(kTopic, type, qos, &publisher);
    if (!writer)
    {
        std::fprintf(stderr, "typed_publisher: CreateTypedPublisher failed: %s\n", writer.message.c_str());
        return 2;
    }
    std::printf("typed_publisher: topic '%s', DDS type '%s', %d sample(s)\n", kTopic, type.type_name.c_str(), count);

    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + kMatchBudget;
    while (publisher->MatchedSubscriptions() == 0 && std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::sleep_for(kPollSlice);
    }
    if (publisher->MatchedSubscriptions() == 0)
    {
        std::fprintf(stderr, "typed_publisher: no subscription matched within %lld ms\n",
                     static_cast<long long>(kMatchBudget.count()));
        return 3;
    }

    float usage[3] = {10.0F, 20.0F, 42.0F};
    for (int index = 0; index < count; ++index)
    {
        aos_status_msg_DeviceInfo sample;
        std::memset(&sample, 0, sizeof(sample));
        sample.model = const_cast<char*>(kDeviceModel);
        sample.cores = 8;
        sample.usage_percent = 42.5F;
        sample.core_usage_percent._buffer = usage;
        sample.core_usage_percent._length = 3;
        sample.core_usage_percent._maximum = 3;
        sample.core_usage_percent._release = false;
        // One field per sample identifies it on the receiving side, so the reader proves the
        // values survived the wire instead of counting messages.
        sample.temperature_c = 50.0F + static_cast<float>(index);
        sample.power_mode = const_cast<char*>("MAXN");
        sample.cpu_model = const_cast<char*>("Orin");
        sample.machine_id = const_cast<char*>(kMachineId);

        SerializedMessage message;
        message.type_name = type.type_name;
        message.payload = ToXcdr1(aos_status_msg_DeviceInfo_desc, &sample);
        const Result published = publisher->Publish(message);
        if (!published)
        {
            std::fprintf(stderr, "typed_publisher: Publish(%d) failed: %s\n", index, published.message.c_str());
            return 4;
        }
        std::printf("typed_publisher: sample %d published, %zu XCDR1 bytes\n", index, message.payload.size());
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }

    std::printf("typed_publisher: %d sample(s) published\n", count);
    return 0;
}