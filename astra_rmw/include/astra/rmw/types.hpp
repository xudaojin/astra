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
#ifndef ASTRA_RMW_TYPES_HPP_
#define ASTRA_RMW_TYPES_HPP_

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace astra
{
    namespace rmw
    {

        /// Version of the backend plugin ABI described by this module.
        ///
        /// A backend library reports the version it was built against through
        /// astra_rmw_backend_abi_version() (see backend_registry.hpp), and
        /// BackendRegistry::LoadLibrary() refuses every other value.
        ///
        /// The ABI consists of the layout of every struct in these headers, the order
        /// of the virtual functions in every interface class listed in
        /// backend_registry.hpp, and the three plugin entry point signatures. Adding a
        /// virtual function is therefore an ABI change: it must be appended after the
        /// last virtual function of its class, and this constant must be incremented in
        /// the same commit.
        ///
        /// History: 1 was the first frozen version; 2 appended
        /// Participant::CountEndpoints(), Participant::GetParticipants() and
        /// Participant::GetEndpointInfo() after Participant::Domain(), and changed the
        /// meaning (not the signature) of Participant::GetTopicNamesAndTypes() from "the
        /// topics this participant registered" to "the DDS graph of the domain".
        constexpr std::uint32_t kBackendAbiVersion = 2;

        /// One message on its way through the transport: the wire identity of a message
        /// type (docs/02-wire-protocol.md §3 and §5) plus the already serialized bytes.
        ///
        /// The payload is opaque here and in every backend: only astra_typesupport turns
        /// it back into a message. A backend copies it into the @c payload field of
        /// astra::dds::WireMessage (include/astra/rmw/dds/wire_message.idl) and never
        /// interprets the bytes.
        ///
        /// Ownership: Publisher::Publish() takes a const reference, Subscription::Take()
        /// copies into the caller's object. A backend must not keep any reference to a
        /// message after the call that delivered it returns.
        struct SerializedMessage
        {
            /// Fully qualified Protobuf name, for example "astra.msg.v1.VehicleState".
            std::string type_name;
            /// Schema hash: exactly 32 lowercase hexadecimal characters
            /// (docs/02-wire-protocol.md §5).
            std::string schema_hash;
            /// Protobuf binary encoding (proto3). Empty is a valid encoding of an empty
            /// message; the bytes are arbitrary and may contain NUL.
            std::vector<std::uint8_t> payload;
            /// Monotonically increasing per publisher; 0 when the producer left it unset.
            std::int64_t sequence_number{0};
            /// Publish time on the publisher's clock, seconds part (Unix epoch).
            std::int64_t stamp_sec{0};
            /// Publish time, nanoseconds part; in [0, 1e9) when the producer set it.
            std::uint32_t stamp_nanosec{0};
        };

        /// Failure classes of this module. kOk is zero so that a value-initialized
        /// Result means success.
        ///
        /// Backends map their vendor error codes into these classes and never invent
        /// new ones; kBackendFailure is the catch-all for "the vendor library said no"
        /// and must carry the vendor message in Result::message.
        enum class ErrorCode
        {
            kOk,
            kInvalidArgument,
            kNotInitialized,
            kAlreadyExists,
            kNotFound,
            kQosIncompatible,
            kSchemaMismatch,
            kProtocolVersionMismatch,
            kSerializeFailed,
            kDeserializeFailed,
            kBackendFailure,
            kUnsupported,
            kTimeout,
        };

        /// Outcome of every fallible operation in this module.
        ///
        /// A Result never carries both a failure code and an empty message: Error()
        /// callers always explain what failed and where, in the form
        /// "astra_rmw: <Where>: <detail>" (docs/00-system-architecture.md §5). The one
        /// deliberate non-failure with a non-kOk code is WaitSet::Wait() reporting
        /// kTimeout for an expired wait; operator bool() is false for it as for any
        /// other non-kOk code, so callers must compare @c code instead of relying on
        /// the conversion when a timeout is a normal outcome.
        struct Result
        {
            ErrorCode code{ErrorCode::kOk};
            std::string message;

            /// True only for kOk.
            explicit operator bool() const noexcept { return code == ErrorCode::kOk; }

            /// Success: code kOk, empty message.
            static Result Ok();

            /// Failure: @p code plus the locatable @p message described above.
            static Result Error(ErrorCode code, std::string message);

            /// Stable name of code(), for example "kQosIncompatible".
            ///
            /// Never null; an out-of-range value returns "kUnknown". The names are part of
            /// the diagnostics contract (tests and logs match on them), so they must not
            /// be renamed.
            const char* code_name() const;
        };

        /// One entry of the discovery view: a topic that exists in the domain together
        /// with the business type it carries.
        ///
        /// Backends report the user facing topic name ("/vehicle/state"), not the
        /// vendor encoding of it (docs/02-wire-protocol.md §3), so that the value can be
        /// compared with what was passed to Participant::CreatePublisher().
        struct TopicNameAndType
        {
            /// User facing topic name, for example "/vehicle/state".
            std::string name;
            /// Fully qualified Protobuf name of the type carried by the topic.
            std::string type_name;
            /// Schema hash of that type; empty only when the backend could not learn it
            /// yet (docs/02-wire-protocol.md §7).
            std::string schema_hash;
        };

        /// How many endpoints of one topic exist in the domain, as reported by
        /// Participant::CountEndpoints().
        ///
        /// Counted across every participant and every process of the domain, including
        /// the endpoints of the querying participant itself.
        struct EndpointCounts
        {
            /// Data writers of the topic.
            std::size_t publishers{0};
            /// Data readers of the topic.
            std::size_t subscribers{0};
        };

        /// One participant of the domain, as reported by Participant::GetParticipants().
        ///
        /// Only the vendor identity of the participant is exposed here. Node names, PIDs
        /// and the rest of the ROS 2 node graph come from rclcpp's discovery_info topic
        /// and are deliberately not part of the rmw layer.
        struct ParticipantInfo
        {
            /// Opaque, domain unique identity of the participant; only equality and
            /// stability are defined. The Cyclone DDS backend reports the 128 bit DDS GUID
            /// as 32 lowercase hex digits in four groups, for example
            /// "0110389d.c28e4d6e.adb26789.000001c1".
            std::string guid;
        };

        /// One endpoint (data writer or data reader) of one topic, as reported by
        /// Participant::GetEndpointInfo().
        struct EndpointInfo
        {
            /// Opaque, domain unique identity of the endpoint (the DDS GUID of the
            /// writer/reader). Stable while the endpoint exists; only equality is defined.
            std::string guid;
            /// True for a data writer, false for a data reader.
            bool is_publisher{false};
            /// Business type the endpoint carries, when the backend can learn it; empty
            /// otherwise. On a single envelope wire protocol this never comes from the DDS
            /// type name: a backend has to read it out of the endpoint identity its own
            /// side published (docs/design/astra_rmw_cyclonedds_cpp.md §3.5).
            std::string type_name;
            /// Schema hash of that type, 32 lowercase hexadecimal characters, or empty
            /// when the endpoint did not publish one.
            std::string schema_hash;
        };

    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_TYPES_HPP_
