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
#ifndef ASTRA_RMW_FASTRTPS_SRC_TOPIC_NAMING_HPP_
#define ASTRA_RMW_FASTRTPS_SRC_TOPIC_NAMING_HPP_

#include <cstddef>
#include <string>

#include "astra/rmw/types.hpp"

namespace astra
{
    namespace rmw
    {
        namespace fastrtps
        {

            /// Namespace every DDS topic name of this wire protocol starts with
            /// (docs/02-wire-protocol.md §3: "/vehicle/state" becomes
            /// "astra__vehicle__state"). The prefix also keeps business topics clear of the
            /// DDS built-in topics that share the domain.
            inline constexpr char kDdsTopicNamePrefix[] = "astra__";
            /// Maximum length of a DDS topic name this backend produces (docs/02 §3).
            inline constexpr std::size_t kMaxDdsTopicNameLength = 200;
            /// How many bytes of the name survive when it has to be truncated.
            inline constexpr std::size_t kTruncatedTopicPrefixLength = 160;
            /// How many schema hash characters disambiguate a truncated name.
            inline constexpr std::size_t kSchemaHashSuffixLength = 16;

            /// Translate a user facing topic name into the DDS topic name of the wire
            /// protocol (docs/02-wire-protocol.md §3).
            ///
            /// The rule: prefix kDdsTopicNamePrefix, drop one leading '/', replace every '/'
            /// with "__". "/vehicle/state" therefore becomes "astra__vehicle__state" and
            /// "vehicle/state" becomes the same name, so a caller cannot accidentally create
            /// two DDS topics for one logical topic. A candidate longer than
            /// kMaxDdsTopicNameLength bytes is truncated to kTruncatedTopicPrefixLength
            /// bytes plus "__" plus the first kSchemaHashSuffixLength characters of
            /// @p schema_hash, so two schemas never share a truncated topic name.
            ///
            /// The rule is byte for byte the one of astra_rmw_cyclonedds_cpp (interop
            /// premise P4, docs/design §6.3): the two implementations are independent, so
            /// test_topic_naming.cc pins the same table for both modules.
            ///
            /// Errors: kInvalidArgument when @p out is null, when @p user_topic is empty, or
            /// when it has no segment left (for example "/").
            Result EncodeTopicName(const std::string& user_topic, const std::string& schema_hash, std::string* out);

            /// Translate a DDS topic name back into the user facing topic name.
            ///
            /// The inverse of EncodeTopicName(): the kDdsTopicNamePrefix is dropped, every "__"
            /// opens a new segment and one leading '/' is restored, so "astra__vehicle__state"
            /// becomes "/vehicle/state" again.
            ///
            /// Two names cannot be recovered, because the encoding is not injective: a user
            /// topic that itself contained "__" (turn__rate) and a truncated name (a topic whose
            /// encoded form exceeded kMaxDdsTopicNameLength) both decode to the canonical form
            /// of what they lost. Discovery only ever needs the canonical form, which is what
            /// makes the loss acceptable (docs/design/astra_rmw_fastrtps_cpp.md §3.6.2).
            ///
            /// Errors: kInvalidArgument when @p out is null, when @p dds_name is outside the
            /// "astra__" namespace (a peer of another middleware, or a builtin topic), or when
            /// nothing but the prefix is left.
            Result DecodeTopicName(const std::string& dds_name, std::string* out);

        } // namespace fastrtps
    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_FASTRTPS_SRC_TOPIC_NAMING_HPP_
