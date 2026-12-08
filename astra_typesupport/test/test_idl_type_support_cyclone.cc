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
// Differential test of the IDL type support (docs/design/astra_typesupport.md "IDL
// 类型支持", docs/08-type-model.md §5): for the same values our Serialize() must produce
// exactly the bytes Cyclone DDS produces.
//
// The two sides come from the same .idl files and are compared in one process:
//   * idl_msgs_gen  -> the C++ structs + schema tables our codec consumes
//   * idlc -l c      -> the C structs + dds_topic_descriptor_t Cyclone's CDR stream
//                       writer consumes (dds_stream_write_sample, encoding version 1)
// Both are generated at build time from the files listed in CMakeLists.txt, so the
// comparison cannot drift away from the inputs.
#include <gtest/gtest.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "astra/typesupport/idl_type_support.hpp"

#include "aos/status/msg/device_info.hpp"
#include "aos/status/msg/network_info.hpp"
#include "aos/status/msg/status_snapshot.hpp"
#include "astra/msg/vehicle_state.hpp"
#include "astra/typesupport_test/msg/containers.hpp"
#include "astra/typesupport_test/msg/everything.hpp"
#include "astra/typesupport_test/msg/optionals.hpp"
#include "astra/typesupport_test/msg/primitives.hpp"
#include "astra/typesupport_test/msg/tail_optional.hpp"

#include "dds/cdr/dds_cdrstream.h"
#include "dds/dds.h"

// idlc generated C code (one header per input .idl).
#include "status.h"
#include "type_support_probe.h"
#include "vehicle_state.h"

namespace
{
    /// "状态" in UTF-8, spelled with escapes so the fixture does not depend on the
    /// encoding of this source file. Split literals keep each escape in range.
    constexpr char kHanState[] = "\xe7\x8a\xb6\xe6\x80\x81";
    constexpr char kMachineId[] = "wt-orin-0001";

    char* text(const char* literal)
    {
        return const_cast<char*>(literal);
    }

    /// The current thread's error message, or "" when no error is set.
    const char* error_text()
    {
        const astra_rcutils_error_state_t* state = astra_rcutils_get_error_state();
        return state != nullptr && state->message != nullptr ? state->message : "";
    }

    std::string hex(const std::vector<std::uint8_t>& bytes)
    {
        std::string printable;
        char one[4] = {'\0', '\0', '\0', '\0'};
        for (std::size_t index = 0; index < bytes.size(); ++index)
        {
            std::snprintf(one, sizeof(one), "%02x", static_cast<unsigned>(bytes[index]));
            if (index != 0)
            {
                printable += ' ';
            }
            printable += one;
        }
        return printable;
    }

    /// Serializes @p message with our codec and returns the bytes.
    template <typename T>
    std::vector<std::uint8_t> astra_bytes(const astra::typesupport::TypeDescriptor& descriptor,
                                          const T& message)
    {
        astra::typesupport::TypeSupport<T> type_support(descriptor);
        std::vector<std::uint8_t> bytes;
        const bool serialized = type_support.Serialize(message, &bytes);
        EXPECT_TRUE(serialized) << type_support.TypeName() << ": " << error_text();
        return bytes;
    }

    /// Serializes @p sample with Cyclone's XCDR1 stream writer and returns the bytes.
    template <typename Sample>
    std::vector<std::uint8_t> cyclone_bytes(const dds_topic_descriptor_t& topic_descriptor,
                                            const Sample& sample)
    {
        dds_cdrstream_desc descriptor;
        dds_cdrstream_desc_from_topic_desc(&descriptor, &topic_descriptor);
        dds_ostream_t stream;
        dds_ostream_init(&stream, &dds_cdrstream_default_allocator, 0, DDSI_RTPS_CDR_ENC_VERSION_1);
        const bool written =
            dds_stream_write_sample(&stream, &dds_cdrstream_default_allocator, &sample, &descriptor);
        std::vector<std::uint8_t> bytes;
        if (written)
        {
            bytes.assign(stream.m_buffer, stream.m_buffer + stream.m_index);
        }
        dds_ostream_fini(&stream, &dds_cdrstream_default_allocator);
        dds_cdrstream_desc_fini(&descriptor, &dds_cdrstream_default_allocator);
        EXPECT_TRUE(written);
        return bytes;
    }

    /// Asserts byte equality with Cyclone and that our decoder reads Cyclone's bytes.
    ///
    /// @param name       case name, used in the failure messages
    /// @param descriptor the schema table of @p message
    /// @param message    the value serialized by our codec
    /// @param topic      Cyclone's topic descriptor of the same IDL type
    /// @param sample     the same value, in Cyclone's generated C layout
    template <typename T, typename Sample>
    void expect_same_bytes(const char* name, const astra::typesupport::TypeDescriptor& descriptor,
                           const T& message, const dds_topic_descriptor_t& topic,
                           const Sample& sample)
    {
        const std::vector<std::uint8_t> ours = astra_bytes(descriptor, message);
        const std::vector<std::uint8_t> theirs = cyclone_bytes(topic, sample);
        EXPECT_EQ(ours, theirs) << name << "\n  astra:   " << hex(ours)
                                << "\n  cyclone: " << hex(theirs);
        if (ours != theirs)
        {
            return;
        }

        // Cyclone's bytes must decode to a value that serializes back to the same bytes,
        // i.e. our reader consumes every member the writer emitted.
        astra::typesupport::TypeSupport<T> type_support(descriptor);
        T decoded{};
        ASSERT_TRUE(type_support.Deserialize(theirs.data(), theirs.size(), &decoded))
            << name << ": " << error_text();
        EXPECT_EQ(astra_bytes(descriptor, decoded), theirs)
            << name << ": re-serializing the decoded value must reproduce the bytes";
    }

    /// Points one of Cyclone's generated dds_sequence_* members at @p buffer.
    template <typename Sequence, typename Element>
    void fill_sequence(Sequence& sequence, Element* buffer, std::uint32_t length)
    {
        sequence._buffer = buffer;
        sequence._length = length;
        sequence._maximum = length;
        sequence._release = false;
    }

    // ---------------------------------------------------------------- vehicle_state.idl

    TEST(IdlTypeSupportCyclone, VehicleStateMatchesCycloneByteForByte)
    {
        // Defaults: an empty string still carries its 4 byte length prefix of 1.
        {
            astra::msg::VehicleState message{};
            astra_msg_VehicleState sample;
            std::memset(&sample, 0, sizeof(sample));
            sample.frame_id = text("");
            expect_same_bytes("VehicleState/default", astra::msg::VehicleState_descriptor, message,
                              astra_msg_VehicleState_desc, sample);
        }
        {
            astra::msg::VehicleState message{};
            message.speed = 1.5;
            message.frame_id = "map";
            message.stamp_ns = 1700000000123456789LL;

            astra_msg_VehicleState sample;
            std::memset(&sample, 0, sizeof(sample));
            sample.speed = 1.5;
            sample.frame_id = text("map");
            sample.stamp_ns = 1700000000123456789LL;
            expect_same_bytes("VehicleState/values", astra::msg::VehicleState_descriptor, message,
                              astra_msg_VehicleState_desc, sample);
        }
    }

    // ---------------------------------------------------------------- status.idl

    TEST(IdlTypeSupportCyclone, DeviceInfoMatchesCycloneByteForByte)
    {
        {
            aos::status::msg::DeviceInfo message{};
            aos_status_msg_DeviceInfo sample;
            std::memset(&sample, 0, sizeof(sample));
            sample.model = text("");
            sample.power_mode = text("");
            sample.cpu_model = text("");
            sample.machine_id = text("");
            expect_same_bytes("DeviceInfo/default", aos::status::msg::DeviceInfo_descriptor, message,
                              aos_status_msg_DeviceInfo_desc, sample);
        }
        {
            // sequence<float> plus strings of uneven length: every padding decision of
            // the 4 and 8 byte alignments shows up in the comparison.
            aos::status::msg::DeviceInfo message{};
            message.model = "orin-nx";
            message.cores = 8;
            message.usage_percent = 42.5F;
            message.core_usage_percent = {1.5F, 2.5F, 3.5F};
            message.temperature_c = 55.25F;
            message.power_mode = "";
            message.cpu_model = "ARMv8.2";
            message.machine_id = kMachineId;

            float core_usage[] = {1.5F, 2.5F, 3.5F};
            aos_status_msg_DeviceInfo sample;
            std::memset(&sample, 0, sizeof(sample));
            sample.model = text("orin-nx");
            sample.cores = 8;
            sample.usage_percent = 42.5F;
            fill_sequence(sample.core_usage_percent, core_usage, 3);
            sample.temperature_c = 55.25F;
            sample.power_mode = text("");
            sample.cpu_model = text("ARMv8.2");
            sample.machine_id = text(kMachineId);
            expect_same_bytes("DeviceInfo/values", aos::status::msg::DeviceInfo_descriptor, message,
                              aos_status_msg_DeviceInfo_desc, sample);
        }
    }

    TEST(IdlTypeSupportCyclone, NetworkInfoMatchesCycloneByteForByte)
    {
        {
            aos::status::msg::NetworkInfo message{};
            aos_status_msg_NetworkInfo sample;
            std::memset(&sample, 0, sizeof(sample));
            sample.name = text("");
            expect_same_bytes("NetworkInfo/default", aos::status::msg::NetworkInfo_descriptor,
                              message, aos_status_msg_NetworkInfo_desc, sample);
        }
        {
            // sequence<string>: an empty element, a short one and a long one.
            aos::status::msg::NetworkInfo message{};
            message.name = "eth0";
            message.up = true;
            message.speed_mbps = 1000.0;
            message.rx_bytes = 4294967296.0;
            message.tx_bytes = 1234.5;
            message.rx_rate = 0.25;
            message.tx_rate = 0.0;
            message.ip_addresses = {"192.168.10.11", "", "fe80::1c2b:3dff:fe4e:5f60"};

            char* addresses[] = {text("192.168.10.11"), text(""), text("fe80::1c2b:3dff:fe4e:5f60")};
            aos_status_msg_NetworkInfo sample;
            std::memset(&sample, 0, sizeof(sample));
            sample.name = text("eth0");
            sample.up = true;
            sample.speed_mbps = 1000.0;
            sample.rx_bytes = 4294967296.0;
            sample.tx_bytes = 1234.5;
            sample.rx_rate = 0.25;
            sample.tx_rate = 0.0;
            fill_sequence(sample.ip_addresses, addresses, 3);
            expect_same_bytes("NetworkInfo/values", aos::status::msg::NetworkInfo_descriptor,
                              message, aos_status_msg_NetworkInfo_desc, sample);
        }
    }

    TEST(IdlTypeSupportCyclone, StatusSnapshotMatchesCycloneByteForByte)
    {
        {
            // Every nested struct present, every sequence empty.
            aos::status::msg::StatusSnapshot message{};
            aos_status_msg_StatusSnapshot sample;
            std::memset(&sample, 0, sizeof(sample));
            sample.device.model = text("");
            sample.device.power_mode = text("");
            sample.device.cpu_model = text("");
            sample.device.machine_id = text("");
            sample.gpu.model = text("");
            expect_same_bytes("StatusSnapshot/default", aos::status::msg::StatusSnapshot_descriptor,
                              message, aos_status_msg_StatusSnapshot_desc, sample);
        }
        {
            // Nested structs, sequence<struct>, sequence<string> inside a sequence element,
            // and a UTF-8 string of an odd length.
            aos::status::msg::StatusSnapshot message{};
            message.device.model = "orin-nx";
            message.device.cores = 8;
            message.device.usage_percent = 12.25F;
            message.device.core_usage_percent = {0.5F, 99.75F};
            message.device.temperature_c = 61.5F;
            message.device.power_mode = "MAXN";
            message.device.cpu_model = std::string("ok-") + kHanState;
            message.device.machine_id = kMachineId;

            message.memory.total = 16257.5;
            message.memory.free = 4096.25;
            message.memory.used = 12161.25;

            message.gpu.available = true;
            message.gpu.model = "Orin";
            message.gpu.usage_percent = 75.0F;
            message.gpu.frequency_mhz = 1300;
            message.gpu.max_frequency_mhz = 1300;
            message.gpu.temperature_c = 58.75F;

            aos::status::msg::DiskInfo disk{};
            disk.device = "/dev/nvme0n1p1";
            disk.partlabel = "";
            disk.mount_point = "/";
            disk.mounted = true;
            disk.total = 468851544064.0;
            disk.free = 212345678901.0;
            disk.used = 256505865163.0;
            disk.read_bytes = 123456789.0;
            disk.write_bytes = 987654321.0;
            disk.read_rate = 0.0;
            disk.write_rate = 1024.5;
            message.disks.disks.push_back(disk);

            aos::status::msg::NetworkInfo network{};
            network.name = "eth0";
            network.up = true;
            network.speed_mbps = 1000.0;
            network.rx_bytes = 4096.0;
            network.tx_bytes = 8192.0;
            network.rx_rate = 1.5;
            network.tx_rate = 2.5;
            network.ip_addresses = {"10.0.0.2", "fe80::1"};
            message.networks.networks.push_back(network);

            message.load.load1 = 0.5;
            message.load.load5 = 1.25;
            message.load.load15 = 2.75;
            message.stamp_ns = 1767225600000000123LL;

            float core_usage[] = {0.5F, 99.75F};
            char* cpu_model = text("ok-\xe7\x8a\xb6\xe6\x80\x81");
            char* addresses[] = {text("10.0.0.2"), text("fe80::1")};
            aos_status_msg_DiskInfo disks[1];
            std::memset(disks, 0, sizeof(disks));
            disks[0].device = text("/dev/nvme0n1p1");
            disks[0].partlabel = text("");
            disks[0].mount_point = text("/");
            disks[0].mounted = true;
            disks[0].total = 468851544064.0;
            disks[0].free = 212345678901.0;
            disks[0].used = 256505865163.0;
            disks[0].read_bytes = 123456789.0;
            disks[0].write_bytes = 987654321.0;
            disks[0].read_rate = 0.0;
            disks[0].write_rate = 1024.5;
            aos_status_msg_NetworkInfo networks[1];
            std::memset(networks, 0, sizeof(networks));
            networks[0].name = text("eth0");
            networks[0].up = true;
            networks[0].speed_mbps = 1000.0;
            networks[0].rx_bytes = 4096.0;
            networks[0].tx_bytes = 8192.0;
            networks[0].rx_rate = 1.5;
            networks[0].tx_rate = 2.5;
            fill_sequence(networks[0].ip_addresses, addresses, 2);

            aos_status_msg_StatusSnapshot sample;
            std::memset(&sample, 0, sizeof(sample));
            sample.device.model = text("orin-nx");
            sample.device.cores = 8;
            sample.device.usage_percent = 12.25F;
            fill_sequence(sample.device.core_usage_percent, core_usage, 2);
            sample.device.temperature_c = 61.5F;
            sample.device.power_mode = text("MAXN");
            sample.device.cpu_model = cpu_model;
            sample.device.machine_id = text(kMachineId);
            sample.memory.total = 16257.5;
            sample.memory.free = 4096.25;
            sample.memory.used = 12161.25;
            sample.gpu.available = true;
            sample.gpu.model = text("Orin");
            sample.gpu.usage_percent = 75.0F;
            sample.gpu.frequency_mhz = 1300;
            sample.gpu.max_frequency_mhz = 1300;
            sample.gpu.temperature_c = 58.75F;
            fill_sequence(sample.disks.disks, disks, 1);
            fill_sequence(sample.networks.networks, networks, 1);
            sample.load.load1 = 0.5;
            sample.load.load5 = 1.25;
            sample.load.load15 = 2.75;
            sample.stamp_ns = 1767225600000000123LL;
            expect_same_bytes("StatusSnapshot/values", aos::status::msg::StatusSnapshot_descriptor,
                              message, aos_status_msg_StatusSnapshot_desc, sample);
        }
    }


    // ------------------------------------------------- test/idl/type_support_probe.idl

    TEST(IdlTypeSupportCyclone, PrimitivesMatchCycloneByteForByte)
    {
        // Every scalar of the docs/08 §5 set in one struct: the 1/2/4/8 byte alignment
        // and every padding gap between two scalars is part of the comparison.
        astra::typesupport_test::msg::Primitives message{};
        message.flag = true;
        message.raw = 0x7fU;
        message.letter = 'A';
        message.i16 = -2;
        message.u16 = 0xfffeU;
        message.i32 = -123456;
        message.u32 = 0xdeadbeefU;
        message.i64 = -1234567890123LL;
        message.u64 = 0x0123456789abcdefULL;
        message.f32 = 1.5F;
        message.f64 = -2.25;
        message.text = std::string("ok-") + kHanState;

        astra_typesupport_test_msg_Primitives sample;
        std::memset(&sample, 0, sizeof(sample));
        sample.flag = true;
        sample.raw = 0x7fU;
        sample.letter = 'A';
        sample.i16 = -2;
        sample.u16 = 0xfffeU;
        sample.i32 = -123456;
        sample.u32 = 0xdeadbeefU;
        sample.i64 = -1234567890123LL;
        sample.u64 = 0x0123456789abcdefULL;
        sample.f32 = 1.5F;
        sample.f64 = -2.25;
        sample.text = text("ok-\xe7\x8a\xb6\xe6\x80\x81");
        expect_same_bytes("Primitives/values", astra::typesupport_test::msg::Primitives_descriptor,
                          message, astra_typesupport_test_msg_Primitives_desc, sample);

        astra::typesupport_test::msg::Primitives defaults{};
        astra_typesupport_test_msg_Primitives default_sample;
        std::memset(&default_sample, 0, sizeof(default_sample));
        default_sample.text = text("");
        expect_same_bytes("Primitives/default", astra::typesupport_test::msg::Primitives_descriptor,
                          defaults, astra_typesupport_test_msg_Primitives_desc, default_sample);
    }

    TEST(IdlTypeSupportCyclone, ContainersMatchCycloneByteForByte)
    {
        {
            astra::typesupport_test::msg::Containers message{};
            astra_typesupport_test_msg_Containers sample;
            std::memset(&sample, 0, sizeof(sample));
            sample.fixed_strings[0] = text("");
            sample.fixed_strings[1] = text("");
            sample.fixed_nested[0].label = text("");
            sample.fixed_nested[1].label = text("");
            expect_same_bytes("Containers/default", astra::typesupport_test::msg::Containers_descriptor,
                              message, astra_typesupport_test_msg_Containers_desc, sample);
        }
        {
            // Scalar and composite sequences, an enumeration sequence, fixed size arrays of
            // scalars, structs and strings: the whole container family of docs/08 §3.
            astra::typesupport_test::msg::Containers message{};
            message.longs = {1, -2, 3};
            message.floats = {0.5F, -1.25F};
            message.doubles = {1.0000000001};
            message.strings = {"a", ""};
            message.colors = {astra::typesupport_test::msg::Color::RED,
                              astra::typesupport_test::msg::Color::BLUE};
            message.nested = {{1, "x"}, {2, ""}};
            message.fixed_i32 = {7, 8, 9};
            message.fixed_f64 = {0.25, -0.5};
            message.fixed_nested = {{{3, "n3"}, {4, "n4"}}};
            message.fixed_strings = {{"s0", "s1"}};
            // A sequence<boolean> element is one octet on the wire and std::vector<bool>
            // is packed in memory: the comparison is what pins the two representations
            // together (S6-2).
            message.bools = {true, false, true};

            std::int32_t longs[] = {1, -2, 3};
            float floats[] = {0.5F, -1.25F};
            double doubles[] = {1.0000000001};
            char* strings[] = {text("a"), text("")};
            astra_typesupport_test_msg_Color colors[] = {astra_typesupport_test_msg_RED,
                                                         astra_typesupport_test_msg_BLUE};
            astra_typesupport_test_msg_Nested nested[2];
            std::memset(nested, 0, sizeof(nested));
            nested[0].value = 1;
            nested[0].label = text("x");
            nested[1].value = 2;
            nested[1].label = text("");

            astra_typesupport_test_msg_Containers sample;
            std::memset(&sample, 0, sizeof(sample));
            fill_sequence(sample.longs, longs, 3);
            fill_sequence(sample.floats, floats, 2);
            fill_sequence(sample.doubles, doubles, 1);
            fill_sequence(sample.strings, strings, 2);
            fill_sequence(sample.colors, colors, 2);
            fill_sequence(sample.nested, nested, 2);
            sample.fixed_i32[0] = 7;
            sample.fixed_i32[1] = 8;
            sample.fixed_i32[2] = 9;
            sample.fixed_f64[0] = 0.25;
            sample.fixed_f64[1] = -0.5;
            sample.fixed_nested[0].value = 3;
            sample.fixed_nested[0].label = text("n3");
            sample.fixed_nested[1].value = 4;
            sample.fixed_nested[1].label = text("n4");
            sample.fixed_strings[0] = text("s0");
            sample.fixed_strings[1] = text("s1");
            bool bools[] = {true, false, true};
            fill_sequence(sample.bools, bools, 3);
            expect_same_bytes("Containers/values", astra::typesupport_test::msg::Containers_descriptor,
                              message, astra_typesupport_test_msg_Containers_desc, sample);
        }
    }

    TEST(IdlTypeSupportCyclone, OptionalsMatchCycloneByteForByte)
    {
        // @optional is a parameter list entry in XCDR1: the presence decision and the
        // 12 byte header of an absent member are both part of the byte comparison.
        {
            astra::typesupport_test::msg::Optionals message{};
            message.always_i32 = -7;
            astra_typesupport_test_msg_Optionals sample;
            std::memset(&sample, 0, sizeof(sample));
            sample.always_i32 = -7;
            expect_same_bytes("Optionals/absent", astra::typesupport_test::msg::Optionals_descriptor,
                              message, astra_typesupport_test_msg_Optionals_desc, sample);
        }
        {
            astra::typesupport_test::msg::Optionals message{};
            message.maybe_i32 = 42;
            message.maybe_text = "hi";
            message.maybe_nested = astra::typesupport_test::msg::Nested{5, "opt"};
            message.always_i32 = -7;

            std::int32_t maybe_i32 = 42;
            astra_typesupport_test_msg_Nested maybe_nested;
            std::memset(&maybe_nested, 0, sizeof(maybe_nested));
            maybe_nested.value = 5;
            maybe_nested.label = text("opt");
            astra_typesupport_test_msg_Optionals sample;
            std::memset(&sample, 0, sizeof(sample));
            sample.maybe_i32 = &maybe_i32;
            sample.maybe_text = text("hi");
            sample.maybe_nested = &maybe_nested;
            sample.always_i32 = -7;
            expect_same_bytes("Optionals/present", astra::typesupport_test::msg::Optionals_descriptor,
                              message, astra_typesupport_test_msg_Optionals_desc, sample);
        }
        {
            // Only the middle member present: the absent header before it and the absent
            // header after it must both land on the same offsets Cyclone uses.
            astra::typesupport_test::msg::Optionals message{};
            message.maybe_text = "only";
            message.always_i32 = 1;
            astra_typesupport_test_msg_Optionals sample;
            std::memset(&sample, 0, sizeof(sample));
            sample.maybe_text = text("only");
            sample.always_i32 = 1;
            expect_same_bytes("Optionals/middle", astra::typesupport_test::msg::Optionals_descriptor,
                              message, astra_typesupport_test_msg_Optionals_desc, sample);
        }
    }

    TEST(IdlTypeSupportCyclone, TrailingOptionalMatchesCycloneByteForByte)
    {
        // An @optional member as the last member: the 7 byte payload is *not* padded at
        // the end of the sample, and only the next write would align.
        astra::typesupport_test::msg::TailOptional message{};
        message.head = 1;
        message.tail = "hi";
        astra_typesupport_test_msg_TailOptional sample;
        std::memset(&sample, 0, sizeof(sample));
        sample.head = 1;
        sample.tail = text("hi");
        expect_same_bytes("TailOptional/present", astra::typesupport_test::msg::TailOptional_descriptor,
                          message, astra_typesupport_test_msg_TailOptional_desc, sample);

        astra::typesupport_test::msg::TailOptional absent{};
        absent.head = 1;
        astra_typesupport_test_msg_TailOptional absent_sample;
        std::memset(&absent_sample, 0, sizeof(absent_sample));
        absent_sample.head = 1;
        expect_same_bytes("TailOptional/absent", astra::typesupport_test::msg::TailOptional_descriptor,
                          absent, astra_typesupport_test_msg_TailOptional_desc, absent_sample);
    }

    TEST(IdlTypeSupportCyclone, EverythingMatchesCycloneByteForByte)
    {
        // Nesting depth 2 with every container family and an @optional member inside a
        // nested struct: alignment origins stay in step with Cyclone throughout.
        astra::typesupport_test::msg::Everything message{};
        message.color = astra::typesupport_test::msg::Color::GREEN;
        message.primitives.flag = true;
        message.primitives.raw = 0x11U;
        message.primitives.letter = 'z';
        message.primitives.i64 = -9;
        message.primitives.f32 = 2.5F;
        message.primitives.f64 = 3.5;
        message.primitives.text = "deep";
        message.containers.floats = {0.5F, -1.25F};
        message.containers.fixed_i32 = {1, 2, 3};
        message.containers.fixed_strings = {{"p", "q"}};
        message.containers.fixed_nested = {{{7, "seven"}, {8, "eight"}}};
        message.optionals.maybe_i32 = 99;
        message.optionals.always_i32 = 1;
        message.nested = astra::typesupport_test::msg::Nested{1234, "tail"};

        float floats[] = {0.5F, -1.25F};
        char* fixed_strings[] = {text("p"), text("q")};
        std::int32_t maybe_i32 = 99;
        astra_typesupport_test_msg_Everything sample;
        std::memset(&sample, 0, sizeof(sample));
        sample.color = astra_typesupport_test_msg_GREEN;
        sample.primitives.flag = true;
        sample.primitives.raw = 0x11U;
        sample.primitives.letter = 'z';
        sample.primitives.i64 = -9;
        sample.primitives.f32 = 2.5F;
        sample.primitives.f64 = 3.5;
        sample.primitives.text = text("deep");
        fill_sequence(sample.containers.floats, floats, 2);
        sample.containers.fixed_i32[0] = 1;
        sample.containers.fixed_i32[1] = 2;
        sample.containers.fixed_i32[2] = 3;
        sample.containers.fixed_strings[0] = fixed_strings[0];
        sample.containers.fixed_strings[1] = fixed_strings[1];
        sample.containers.fixed_nested[0].value = 7;
        sample.containers.fixed_nested[0].label = text("seven");
        sample.containers.fixed_nested[1].value = 8;
        sample.containers.fixed_nested[1].label = text("eight");
        sample.optionals.maybe_i32 = &maybe_i32;
        sample.optionals.always_i32 = 1;
        sample.nested.value = 1234;
        sample.nested.label = text("tail");
        expect_same_bytes("Everything/values", astra::typesupport_test::msg::Everything_descriptor,
                          message, astra_typesupport_test_msg_Everything_desc, sample);
    }

    TEST(IdlTypeSupportCyclone, RejectsTruncatedSamplesAndIgnoresTrailingBytes)
    {
        astra::typesupport_test::msg::TailOptional message{};
        message.head = 1;
        message.tail = "hi";
        const std::vector<std::uint8_t> bytes =
            astra_bytes(astra::typesupport_test::msg::TailOptional_descriptor, message);
        ASSERT_EQ(bytes.size(), 23U);

        astra::typesupport::TypeSupport<astra::typesupport_test::msg::TailOptional> type_support(
            astra::typesupport_test::msg::TailOptional_descriptor);
        for (std::size_t size = 0; size < bytes.size(); ++size)
        {
            astra::typesupport_test::msg::TailOptional decoded{};
            EXPECT_FALSE(type_support.Deserialize(bytes.data(), size, &decoded))
                << "a " << size << " byte prefix of a " << bytes.size() << " byte sample must be rejected";
        }

        // docs/02-wire-protocol.md §8: a newer sender may append members; the bytes of the
        // known members stay readable.
        std::vector<std::uint8_t> padded = bytes;
        padded.push_back(0xaaU);
        astra::typesupport_test::msg::TailOptional decoded{};
        EXPECT_TRUE(type_support.Deserialize(padded.data(), padded.size(), &decoded));
        EXPECT_EQ(decoded.tail, "hi");
    }

// The publish bridge of the rmw backends needs the real DDS type of T, not only the schema
    // table: TypeSupport<T>::DdsDescriptor() is the ADL hook every generated header declares,
    // and it returns the descriptor idlc produced from the same .idl (docs/design/astra_idl.md
    // "IDL 生成路径"). Comparing it against the C symbol is what pins the flattened name the
    // generator computes to the one the C generator actually emitted.
    TEST(IdlTypeSupportCyclone, ExposesTheDdsDescriptorOfTheGeneratedType)
    {
        astra::typesupport::TypeSupport<aos::status::msg::DeviceInfo> device;
        ASSERT_NE(device.DdsDescriptor(), nullptr);
        EXPECT_EQ(device.DdsDescriptor(), &aos_status_msg_DeviceInfo_desc);
        EXPECT_STREQ(device.DdsDescriptor()->m_typename, device.TypeName());
        EXPECT_STREQ(device.DdsDescriptor()->m_typename, "aos::status::msg::DeviceInfo");

        astra::typesupport::TypeSupport<astra::typesupport_test::msg::Everything> everything;
        ASSERT_NE(everything.DdsDescriptor(), nullptr);
        EXPECT_EQ(everything.DdsDescriptor(), &astra_typesupport_test_msg_Everything_desc);
        EXPECT_STREQ(everything.DdsDescriptor()->m_typename, everything.TypeName());

        // A type without the generated hook has no real DDS type, and the accessor says so
        // instead of failing to compile: that nullptr is what a backend reads as "this type
        // only exists on the envelope wire protocol" (docs/03-decisions.md D21).
        struct HandWritten
        {
            std::int32_t value = 0;
        };
        const astra::typesupport::FieldDescriptor fields[] = {
            {"value", 0, astra::typesupport::FieldKind::kInt32, false, -1, nullptr, nullptr,
             astra::typesupport::FieldKind::kBool}};
        // A hand written table carries no schema hash: nothing in the IDL path requires one
        // (docs/08-type-model.md §2 appends the member, it does not make it mandatory), and
        // only the TypeSupportPtr bridge of astra_typesupport refuses a null hash.
        const astra::typesupport::TypeDescriptor descriptor{
            "astra.test.handwritten.HandWritten", astra::typesupport::Extensibility::kFinal, false, fields, 1,
            nullptr, nullptr, 0, astra::typesupport::FieldKind::kBool, nullptr};
        astra::typesupport::TypeSupport<HandWritten> hand_written(descriptor);
        EXPECT_EQ(hand_written.DdsDescriptor(), nullptr);
    }

} // namespace
