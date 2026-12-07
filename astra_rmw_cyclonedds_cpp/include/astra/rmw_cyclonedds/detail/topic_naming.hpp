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
#ifndef ASTRA_RMW_CYCLONEDDS_SRC_TOPIC_NAMING_HPP_
#define ASTRA_RMW_CYCLONEDDS_SRC_TOPIC_NAMING_HPP_

#include <cstddef>
#include <string>

#include "astra/rmw/types.hpp"

namespace astra
{
    namespace rmw
    {
        namespace cyclonedds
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
            /// Errors: kInvalidArgument when @p out is null, when @p user_topic is empty, or
            /// when it has no segment left (for example "/").
            Result EncodeTopicName(const std::string& user_topic, const std::string& schema_hash, std::string* out);

            /// Translate a DDS topic name of the wire protocol back into the user facing topic
            /// name: the inverse of EncodeTopicName() for every name it produces.
            ///
            /// "astra__vehicle__state" becomes "/vehicle/state", so the graph query can report
            /// what the caller of Participant::CreatePublisher() passed in. Two properties are
            /// worth naming, because a caller must not assume more:
            ///
            ///  - the result always carries the leading '/', i.e. it is the canonical form:
            ///    "vehicle/state" and "/vehicle/state" encode to the same DDS name and both
            ///    decode to "/vehicle/state";
            ///  - a user topic that contains a segment with a literal "__" cannot be
            ///    distinguished from a nested one (EncodeTopicName() maps both to the same DDS
            ///    name on purpose), and a name above kMaxDdsTopicNameLength was truncated at
            ///    encode time: such a name decodes to a stable, unique, but not identical
            ///    string.
            ///
            /// Errors: kInvalidArgument (null @p out, no kDdsTopicNamePrefix, or nothing left
            /// after it).
            Result DecodeTopicName(const std::string& dds_name, std::string* out);

        } // namespace cyclonedds
    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_CYCLONEDDS_SRC_TOPIC_NAMING_HPP_
