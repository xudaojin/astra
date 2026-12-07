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
 * @date    2026-12-07
 *****************************************************************************/
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "astra/typesupport/idl_type_support.hpp"
#include "astra_consumer_Telemetry.hpp"
#include "astra_std_msgs_msg_Header.hpp"

// Uses the installed package the way a downstream project does: the generated header of
// astra_std_msgs, the exported target behind it, and the DDS descriptor idlc produced for
// the type -- plus a message of the consumer's own, generated at build time.

int main()
{
    astra_std_msgs::msg::Header written;
    written.stamp.sec = 12;
    written.stamp.nanosec = 500U;
    written.frame_id = "map";

    astra::typesupport::TypeSupport<astra_std_msgs::msg::Header> header_support(
        astra_std_msgs::msg::Header_descriptor);
    // A consumer never sees the Cyclone headers, so it asks "is this a real DDS type?"
    // instead of reading dds_topic_descriptor::m_typename (which the package's own test
    // does, docs/design/astra_std_msgs.md section 6).
    if (header_support.DdsDescriptor() == nullptr)
    {
        std::fprintf(stderr, "%s has no DDS type\n", header_support.TypeName());
        return 1;
    }
    std::vector<std::uint8_t> bytes;
    if (!header_support.Serialize(written, &bytes))
    {
        std::fprintf(stderr, "cannot serialize %s\n", header_support.TypeName());
        return 1;
    }

    astra_std_msgs::msg::Header read;
    if (!header_support.Deserialize(bytes.data(), bytes.size(), &read))
    {
        std::fprintf(stderr, "cannot deserialize %s\n", header_support.TypeName());
        return 1;
    }
    if (read.stamp.sec != written.stamp.sec || read.stamp.nanosec != written.stamp.nanosec ||
        read.frame_id != written.frame_id)
    {
        std::fprintf(stderr, "the round trip did not preserve %s\n", header_support.TypeName());
        return 1;
    }

    astra::consumer::Telemetry telemetry;
    telemetry.value = 2.5;
    telemetry.sensor_id = "gps";
    astra::typesupport::TypeSupport<astra::consumer::Telemetry> telemetry_support(
        astra::consumer::Telemetry_descriptor);
    std::vector<std::uint8_t> telemetry_bytes;
    if (!telemetry_support.Serialize(telemetry, &telemetry_bytes))
    {
        std::fprintf(stderr, "cannot serialize %s\n", telemetry_support.TypeName());
        return 1;
    }

    std::printf("Header: %s (%zu bytes, real DDS type)\n", header_support.TypeName(), bytes.size());
    std::printf("Telemetry: %s (%zu bytes)\n", telemetry_support.TypeName(), telemetry_bytes.size());
    return 0;
}
