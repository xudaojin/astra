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
#ifndef ASTRA_RMW_FASTRTPS_SRC_ENDPOINT_IDENTITY_HPP_
#define ASTRA_RMW_FASTRTPS_SRC_ENDPOINT_IDENTITY_HPP_

#include <cstddef>
#include <string>

#include <fastdds/dds/core/policy/QosPolicies.hpp>

#include "astra/rmw/types.hpp"

namespace astra
{
    namespace rmw
    {
        namespace fastrtps
        {

            /// Namespace of the one-line endpoint identity this backend writes into the
            /// standard DDS USER_DATA QoS of every writer and reader it creates.
            ///
            /// Why USER_DATA: the wire protocol has exactly one DDS type
            /// (astra::dds::WireMessage, docs/02-wire-protocol.md §1/D1), so the DDS
            /// discovery data of an endpoint says nothing about the business type it
            /// carries. USER_DATA is the one standard QoS policy that discovery carries
            /// verbatim from a writer/reader to every other participant, needs no extra
            /// topic and no change of the wire format. A peer that does not set it is still
            /// discoverable; its business identity is simply unknown
            /// (docs/design/astra_rmw_fastrtps_cpp.md §3.6.1).
            ///
            /// The encoding is byte for byte the one of astra_rmw_cyclonedds_cpp: a graph
            /// query of either backend reads the identity the other one published, which is
            /// what makes a mixed domain listable (docs/design §6.3).
            inline constexpr char kEndpointIdentityPrefix[] = "astra:";
            /// Field names inside the identity, "key=value" pairs separated by kFieldSeparator.
            inline constexpr char kEndpointTypeField[] = "type";
            inline constexpr char kEndpointSchemaField[] = "schema";
            inline constexpr char kEndpointFieldSeparator = ';';
            inline constexpr char kEndpointFieldAssignment = '=';
            /// Largest identity in bytes. DDSI-RTPS carries USER_DATA as a parameter and
            /// recommends at most 256 bytes; a longer identity is shortened, never silently
            /// dropped (the caller reports one warning).
            inline constexpr std::size_t kMaxEndpointIdentityLength = 256;

            /// Encode the business identity of an endpoint as
            /// "astra:type=<type_name>;schema=<schema_hash>".
            ///
            /// @param type_name   fully qualified business type name; must not be empty.
            /// @param schema_hash 32 lowercase hex characters, or empty when the caller has
            ///                    none (the schema field is then omitted).
            /// @param[out] truncated set to true when the encoded text had to be shortened to
            ///                       kMaxEndpointIdentityLength.
            ///
            /// Truncation keeps the result decodable: the schema field is dropped first (it
            /// is worthless without its full 32 characters), and only then is the type name
            /// cut to fit.
            std::string EncodeEndpointIdentity(const std::string& type_name, const std::string& schema_hash,
                                               bool* truncated);

            /// Decode what EncodeEndpointIdentity() produced out of @p text/@p size.
            ///
            /// @return false when the bytes do not belong to this namespace ("astra:" prefix
            ///         missing), in which case both outputs stay empty. A peer inside the
            ///         namespace that omitted a field yields an empty field, not a failure.
            bool DecodeEndpointIdentity(const char* text, std::size_t size, std::string* type_name,
                                        std::string* schema_hash);

            /// Write the identity of (@p type_name, @p schema_hash) into @p policy.
            ///
            /// Errors: kInvalidArgument (null @p policy or empty @p type_name).
            Result ApplyEndpointIdentity(eprosima::fastdds::dds::UserDataQosPolicy* policy, const std::string& type_name,
                                         const std::string& schema_hash, bool* truncated);

            /// Read the identity back out of @p policy.
            ///
            /// @return false when the policy carries no identity of this namespace, which is
            ///         the normal case for a peer that is not this backend.
            bool DecodeEndpointIdentityOf(const eprosima::fastdds::dds::UserDataQosPolicy& policy,
                                          std::string* type_name, std::string* schema_hash);

        } // namespace fastrtps
    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_FASTRTPS_SRC_ENDPOINT_IDENTITY_HPP_
