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
#ifndef ASTRA_RMW_FASTRTPS_SRC_WIRE_MESSAGE_HPP_
#define ASTRA_RMW_FASTRTPS_SRC_WIRE_MESSAGE_HPP_

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include <fastdds/dds/topic/TopicDataType.hpp>
#include <fastdds/rtps/common/InstanceHandle.h>
#include <fastdds/rtps/common/SerializedPayload.h>

#include "astra/rmw/types.hpp"

namespace astra
{
    namespace rmw
    {
        namespace fastrtps
        {

            /// DDS type name of the envelope (docs/design §6.3 P3).
            ///
            /// It must be byte for byte the name the Cyclone DDS backend registers for the
            /// same IDL (idlc emits it from "module astra { module dds {"). A different name
            /// means the two backends never match, silently. test_wire_codec.cc compares
            /// this constant with the generated Cyclone descriptor at run time.
            inline constexpr char kDdsTypeName[] = "astra::dds::WireMessage";

            /// Initial payload size handed to Fast DDS as TopicDataType::m_typeSize, in bytes.
            ///
            /// The envelope itself is unbounded (sequence<octet>), so this is a starting size:
            /// the payload pool grows for a larger sample under the default
            /// PREALLOCATED_WITH_REALLOC memory policy. It must not be 0: Fast DDS 2.14.7 turns
            /// a zero size into a null payload pool and then dereferences it while creating a
            /// DataWriter (docs/design §8.5).
            inline constexpr std::size_t kWireInitialPayloadSize = 1024;

            /// In-memory form of astra::dds::WireMessage (the single IDL copy lives in
            /// astra_rmw/include/astra/rmw/dds/wire_message.idl).
            ///
            /// Hand written on purpose: fastddsgen is not available on this machine, and the
            /// layout is frozen by the IDL, not by a generator (docs/design §3.4).
            struct WireMessage
            {
                std::uint8_t version_major{0};
                std::uint8_t version_minor{0};
                std::string type_name;
                std::string schema_hash;
                std::uint8_t flags{0};
                std::int64_t sequence_number{0};
                std::int64_t stamp_sec{0};
                std::uint32_t stamp_nanosec{0};
                std::vector<std::uint8_t> payload;
            };

            /// One decoded envelope: the payload the rmw interface carries plus the fields
            /// it does not, which the subscription still has to judge
            /// (docs/02-wire-protocol.md §3 and §8).
            struct DecodedWireMessage
            {
                SerializedMessage message;
                std::uint8_t version_major{0};
                std::uint8_t version_minor{0};
                std::uint8_t flags{0};
            };

            /// Exact CDR size of @p message: the 4 byte encapsulation header plus the body.
            ///
            /// Alignment is computed on the body (the RTPS representation header is not part
            /// of the CDR stream for alignment purposes), which is what FastCDR does when it
            /// is constructed with CdrVersion::DDS_CDR.
            std::size_t SerializedWireSize(const WireMessage& message);

            /// Serialize @p message into @p payload, encapsulation header included.
            ///
            /// The padding bytes of the CDR stream are zeroed before writing, so the same
            /// logical message always produces the same bytes (Cyclone DDS zeroes its
            /// padding too); that is what makes the byte comparison of
            /// test_wire_codec.cc meaningful.
            ///
            /// Errors: false for a null @p payload or a buffer smaller than
            /// SerializedWireSize(); a FastCDR exception is caught and reported as false,
            /// never propagated into a DDS thread.
            bool SerializeWireMessage(const WireMessage& message,
                                      eprosima::fastrtps::rtps::SerializedPayload_t* payload);

            /// Deserialize the CDR payload of @p payload into @p message (header consumed).
            ///
            /// Errors: false for a null/empty payload, a missing representation header, a
            /// truncated body or an unsupported representation; @p message is only assigned
            /// on success.
            bool DeserializeWireMessage(const eprosima::fastrtps::rtps::SerializedPayload_t& payload,
                                        WireMessage* message);

            /// Serialize @p message into a fresh byte vector (header included). Test helper
            /// that keeps the expected-byte comparisons out of the DDS payload plumbing.
            std::vector<std::uint8_t> SerializeToBytes(const WireMessage& message);

            /// Build the envelope for @p message (version and flags are set here, never by
            /// the caller).
            ///
            /// Errors: kInvalidArgument for a null @p out; kSerializeFailed when a field is
            /// too long for its 32 bit wire length.
            Result EncodeWireMessage(const SerializedMessage& message, WireMessage* out);

            /// Convert a received envelope into @p out without interpreting the payload.
            ///
            /// This is structural validation only: the protocol version and the business
            /// identity are reported, not judged, because whether a sample may be delivered
            /// is the subscription's decision (docs/02-wire-protocol.md §3).
            ///
            /// Errors: kInvalidArgument for a null @p out.
            Result DecodeWireMessage(const WireMessage& wire, DecodedWireMessage* out);

            /// The hand written Fast DDS TopicDataType of astra::dds::WireMessage.
            ///
            /// Type information auto-fill is disabled: Cyclone advertises the XTypes type
            /// information generated from the IDL, and a locally invented one could only
            /// diverge from it (docs/design §6.3 P3).
            class WireMessageType final : public eprosima::fastdds::dds::TopicDataType
            {
            public:
                WireMessageType();
                ~WireMessageType() override = default;

                WireMessageType(const WireMessageType&) = delete;
                WireMessageType& operator=(const WireMessageType&) = delete;

                bool serialize(void* data, eprosima::fastrtps::rtps::SerializedPayload_t* payload) override;
                bool deserialize(eprosima::fastrtps::rtps::SerializedPayload_t* payload, void* data) override;

                std::function<std::uint32_t()> getSerializedSizeProvider(void* data) override;

                void* createData() override;
                void deleteData(void* data) override;

                bool getKey(void* data, eprosima::fastrtps::rtps::InstanceHandle_t* ihandle, bool force_md5) override;
            };

        } // namespace fastrtps
    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_FASTRTPS_SRC_WIRE_MESSAGE_HPP_
