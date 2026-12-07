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
// Subscriber half of the cross process typed topic test
// (docs/design/astra_rmw_cyclonedds_cpp.md "typed topic"): a reader on the real DDS type
// aos.status.msg.DeviceInfo of examples/idl/status.idl, on a topic another process creates
// from the same idlc descriptor.
//
// Usage: cross_process_typed_subscriber [count]
// Environment: ASTRA_TEST_DOMAIN (default 73).
//
// Exit codes: 0 every expected sample arrived and validated, 1 bad arguments,
// 2 backend/participant setup, 5 take failed, 6 timeout with samples missing,
// 7 a field did not match, 8 an unexpected sample.

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include <dds/cdr/dds_cdrstream.h>
#include <dds/dds.h>

#include "astra/rmw/participant.hpp"
#include "astra/rmw/qos.hpp"
#include "astra/rmw/subscription.hpp"
#include "astra/rmw/types.hpp"
#include "astra/rmw_cyclonedds/detail/backend.hpp"
#include "astra/rmw_cyclonedds/detail/typed_topic.hpp"
#include "status.h"

namespace
{

    using astra::rmw::BackendOptions;
    using astra::rmw::Participant;
    using astra::rmw::Qos;
    using astra::rmw::Result;
    using astra::rmw::SerializedMessage;
    using astra::rmw::Subscription;
    using astra::rmw::cyclonedds::CycloneBackend;
    using astra::rmw::cyclonedds::DdsType;
    using astra::rmw::cyclonedds::TypedParticipant;

    constexpr char kTopic[] = "/typed/device_info";
    constexpr char kDeviceModel[] = "orin-nx";
    constexpr char kMachineId[] = "wt-orin-0001";
    constexpr std::chrono::seconds kReceiveBudget(20);
    constexpr std::chrono::milliseconds kPollSlice(20);

    /// Reads @p bytes back with the XCDR1 stream reader of the same descriptor, which is
    /// what astra::typesupport::TypeSupport<T>::Deserialize() does with them.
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

} // namespace

int main(int argc, char** argv)
{
    const int count = argc > 1 ? std::atoi(argv[1]) : 5;
    if (count <= 0)
    {
        std::fprintf(stderr, "typed_subscriber: the sample count must be positive\n");
        return 1;
    }

    const char* domain = std::getenv("ASTRA_TEST_DOMAIN");
    CycloneBackend backend;
    BackendOptions options;
    options.domain = domain != nullptr ? domain : "73";
    const Result initialized = backend.Init(options);
    if (!initialized)
    {
        std::fprintf(stderr, "typed_subscriber: Init failed: %s\n", initialized.message.c_str());
        return 2;
    }
    std::unique_ptr<Participant> participant;
    const Result created = backend.CreateParticipant(&participant);
    if (!created)
    {
        std::fprintf(stderr, "typed_subscriber: CreateParticipant failed: %s\n", created.message.c_str());
        return 2;
    }
    TypedParticipant* typed = dynamic_cast<TypedParticipant*>(participant.get());
    if (typed == nullptr)
    {
        std::fprintf(stderr, "typed_subscriber: the participant has no typed extension\n");
        return 2;
    }

    Qos qos;
    qos.reliability = astra::rmw::Reliability::kReliable;
    qos.depth = 10;

    // The third field is the bounded decoder, and it is empty on purpose: Take() takes the
    // sample through dds_take() and never decodes caller supplied bytes through Cyclone's
    // CDR reader, so a subscription needs none (docs/design/astra_rmw_cyclonedds_cpp.md 3.7).
    const DdsType type{aos_status_msg_DeviceInfo_desc.m_typename, &aos_status_msg_DeviceInfo_desc, {}};
    std::unique_ptr<Subscription> subscription;
    const Result reader = typed->CreateTypedSubscription(kTopic, type, qos, 10, &subscription);
    if (!reader)
    {
        std::fprintf(stderr, "typed_subscriber: CreateTypedSubscription failed: %s\n", reader.message.c_str());
        return 2;
    }
    std::printf("typed_subscriber: topic '%s', DDS type '%s', expecting %d sample(s)\n", kTopic,
                type.type_name.c_str(), count);

    std::set<int> seen;
    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + kReceiveBudget;
    while (static_cast<int>(seen.size()) < count && std::chrono::steady_clock::now() < deadline)
    {
        SerializedMessage message;
        bool taken = false;
        bool has_more = false;
        const Result result = subscription->Take(&message, &taken, &has_more);
        if (!result)
        {
            std::fprintf(stderr, "typed_subscriber: Take failed: %s\n", result.message.c_str());
            return 5;
        }
        if (!taken)
        {
            std::this_thread::sleep_for(kPollSlice);
            continue;
        }
        if (message.type_name != type.type_name)
        {
            std::fprintf(stderr, "typed_subscriber: a sample of type '%s' arrived, expected '%s'\n",
                         message.type_name.c_str(), type.type_name.c_str());
            return 7;
        }

        aos_status_msg_DeviceInfo sample;
        std::memset(&sample, 0, sizeof(sample));
        FromXcdr1(aos_status_msg_DeviceInfo_desc, message.payload, &sample);

        if (sample.model == nullptr || std::strcmp(sample.model, kDeviceModel) != 0 || sample.cores != 8 ||
            sample.usage_percent != 42.5F || sample.core_usage_percent._length != 3 ||
            sample.core_usage_percent._buffer == nullptr || sample.core_usage_percent._buffer[0] != 10.0F ||
            sample.core_usage_percent._buffer[1] != 20.0F || sample.core_usage_percent._buffer[2] != 42.0F ||
            sample.power_mode == nullptr || std::strcmp(sample.power_mode, "MAXN") != 0 || sample.cpu_model == nullptr ||
            std::strcmp(sample.cpu_model, "Orin") != 0 || sample.machine_id == nullptr ||
            std::strcmp(sample.machine_id, kMachineId) != 0)
        {
            std::fprintf(stderr, "typed_subscriber: a field of the received DeviceInfo did not match\n");
            dds_sample_free(&sample, &aos_status_msg_DeviceInfo_desc, DDS_FREE_CONTENTS);
            return 7;
        }

        const int index = static_cast<int>(sample.temperature_c - 50.0F);
        if (index < 0 || index >= count)
        {
            std::fprintf(stderr, "typed_subscriber: temperature_c %.2f identifies no sample\n",
                         static_cast<double>(sample.temperature_c));
            dds_sample_free(&sample, &aos_status_msg_DeviceInfo_desc, DDS_FREE_CONTENTS);
            return 8;
        }
        std::printf("typed_subscriber: sample %d of type '%s', %zu XCDR1 bytes\n", index, message.type_name.c_str(),
                    message.payload.size());
        seen.insert(index);
        dds_sample_free(&sample, &aos_status_msg_DeviceInfo_desc, DDS_FREE_CONTENTS);
    }

    if (static_cast<int>(seen.size()) != count)
    {
        std::fprintf(stderr, "typed_subscriber: only %zu of %d sample(s) arrived\n", seen.size(), count);
        return 6;
    }

    std::printf("typed_subscriber: all %d sample(s) of '%s' received and validated\n", count, type.type_name.c_str());
    return 0;
}