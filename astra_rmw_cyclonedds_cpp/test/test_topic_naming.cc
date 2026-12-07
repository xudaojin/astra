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
#include <gtest/gtest.h>

#include <cstddef>
#include <string>

#include "astra/rmw/types.hpp"
#include "astra/rmw_cyclonedds/detail/topic_naming.hpp"

namespace
{

    using astra::rmw::ErrorCode;
    using astra::rmw::cyclonedds::EncodeTopicName;
    using astra::rmw::cyclonedds::kDdsTopicNamePrefix;
    using astra::rmw::cyclonedds::kMaxDdsTopicNameLength;
    using astra::rmw::cyclonedds::kSchemaHashSuffixLength;
    using astra::rmw::cyclonedds::kTruncatedTopicPrefixLength;

    constexpr char kSchemaHash[] = "0123456789abcdef0123456789abcdef";
    constexpr char kOtherSchemaHash[] = "fedcba9876543210fedcba9876543210";

} // namespace

// docs/02-wire-protocol.md §3: "/vehicle/state" becomes "astra__vehicle__state".
TEST(TopicNaming, MapsSlashesToDoubleUnderscore)
{
    std::string out;
    ASSERT_TRUE(EncodeTopicName("/vehicle/state", kSchemaHash, &out));
    EXPECT_EQ("astra__vehicle__state", out);

    // The same logical topic without the leading slash must not produce a second
    // DDS topic name.
    ASSERT_TRUE(EncodeTopicName("vehicle/state", kSchemaHash, &out));
    EXPECT_EQ("astra__vehicle__state", out);

    ASSERT_TRUE(EncodeTopicName("/vehicle", kSchemaHash, &out));
    EXPECT_EQ("astra__vehicle", out);

    ASSERT_TRUE(EncodeTopicName("state", kSchemaHash, &out));
    EXPECT_EQ("astra__state", out);

    // Only the leading slash is dropped; a nested name keeps its segments.
    ASSERT_TRUE(EncodeTopicName("/a/b/c", kSchemaHash, &out));
    EXPECT_EQ("astra__a__b__c", out);

    EXPECT_EQ(std::string(kDdsTopicNamePrefix) + "a__b__c", out);
}

TEST(TopicNaming, RejectsNamesThatNormaliseToEmpty)
{
    std::string out = "untouched";
    const astra::rmw::Result empty = EncodeTopicName("", kSchemaHash, &out);
    EXPECT_EQ(ErrorCode::kInvalidArgument, empty.code);
    EXPECT_FALSE(empty.message.empty());
    EXPECT_EQ("untouched", out) << "a rejected name must not touch the output";

    // "/" has no segment left after the leading slash is removed.
    EXPECT_EQ(ErrorCode::kInvalidArgument, EncodeTopicName("/", kSchemaHash, &out).code);
    EXPECT_EQ("untouched", out);
}

TEST(TopicNaming, RejectsNullOutput)
{
    EXPECT_EQ(ErrorCode::kInvalidArgument, EncodeTopicName("/vehicle/state", kSchemaHash, nullptr).code);
}

TEST(TopicNaming, TruncatesOverlongNamesWithTheSchemaHash)
{
    const std::string overlong = "/" + std::string(250, 'a');
    std::string truncated;
    ASSERT_TRUE(EncodeTopicName(overlong, kSchemaHash, &truncated));

    EXPECT_EQ(kTruncatedTopicPrefixLength + 2 + kSchemaHashSuffixLength, truncated.size());
    EXPECT_LE(truncated.size(), kMaxDdsTopicNameLength);
    const std::string full_prefix = std::string(kDdsTopicNamePrefix) + std::string(250, 'a');
    EXPECT_EQ(full_prefix.substr(0, kTruncatedTopicPrefixLength), truncated.substr(0, kTruncatedTopicPrefixLength));
    EXPECT_EQ("__", truncated.substr(kTruncatedTopicPrefixLength, 2));
    EXPECT_EQ(std::string(kSchemaHash).substr(0, kSchemaHashSuffixLength),
              truncated.substr(kTruncatedTopicPrefixLength + 2));

    // Two schemas never collide on one truncated topic name.
    std::string other;
    ASSERT_TRUE(EncodeTopicName(overlong, kOtherSchemaHash, &other));
    EXPECT_NE(truncated, other);
}

TEST(TopicNaming, KeepsANameAtTheLimitAndTruncatesOneByteOver)
{
    // The limit applies to the DDS name, prefix included: 200 bytes is accepted.
    const std::size_t tail_at_limit = kMaxDdsTopicNameLength - std::string(kDdsTopicNamePrefix).size();
    std::string out;
    const std::string at_limit(tail_at_limit, 'b');
    ASSERT_TRUE(EncodeTopicName(at_limit, kSchemaHash, &out));
    EXPECT_EQ(std::string(kDdsTopicNamePrefix) + at_limit, out);
    EXPECT_EQ(kMaxDdsTopicNameLength, out.size());

    const std::string over(tail_at_limit + 1, 'c');
    ASSERT_TRUE(EncodeTopicName(over, kSchemaHash, &out));
    EXPECT_EQ(kTruncatedTopicPrefixLength + 2 + kSchemaHashSuffixLength, out.size());
}

TEST(TopicNaming, IsDeterministicAndToleratesAnEmptySchemaHash)
{
    std::string first;
    std::string second;
    ASSERT_TRUE(EncodeTopicName("/vehicle/state", kSchemaHash, &first));
    ASSERT_TRUE(EncodeTopicName("/vehicle/state", kSchemaHash, &second));
    EXPECT_EQ(first, second);
    EXPECT_EQ(0U, first.rfind(kDdsTopicNamePrefix, 0)) << "every name starts with the prefix";

    std::string truncated;
    ASSERT_TRUE(EncodeTopicName("/" + std::string(400, 'd'), "", &truncated));
    EXPECT_EQ(kTruncatedTopicPrefixLength + 2, truncated.size());
}

// The graph query reports user facing names, so the DDS name has to come back:
// DecodeTopicName() is the inverse of EncodeTopicName() for every name it produces
// (docs/design/astra_rmw_cyclonedds_cpp.md §4.3 (a)).
TEST(TopicNaming, DecodesBackToTheCanonicalUserTopic)
{
    std::string decoded;
    ASSERT_TRUE(astra::rmw::cyclonedds::DecodeTopicName("astra__vehicle__state", &decoded));
    EXPECT_EQ("/vehicle/state", decoded);

    ASSERT_TRUE(astra::rmw::cyclonedds::DecodeTopicName("astra__vehicle", &decoded));
    EXPECT_EQ("/vehicle", decoded);

    ASSERT_TRUE(astra::rmw::cyclonedds::DecodeTopicName("astra__a__b__c", &decoded));
    EXPECT_EQ("/a/b/c", decoded);

    // Both encodings of one logical topic decode to the same canonical form.
    std::string from_plain;
    std::string from_encoded;
    ASSERT_TRUE(EncodeTopicName("vehicle/state", kSchemaHash, &from_plain));
    ASSERT_TRUE(EncodeTopicName("/vehicle/state", kSchemaHash, &from_encoded));
    EXPECT_EQ(from_plain, from_encoded);
    ASSERT_TRUE(astra::rmw::cyclonedds::DecodeTopicName(from_encoded, &decoded));
    EXPECT_EQ("/vehicle/state", decoded);

    // A single underscore is data, only the doubled one is a segment separator.
    ASSERT_TRUE(astra::rmw::cyclonedds::DecodeTopicName("astra__a_b__c", &decoded));
    EXPECT_EQ("/a_b/c", decoded);

    // What cannot come back exactly is documented: a literal "__" in a segment and a name
    // that had to be truncated both decode to a stable, unique, but different string.
    ASSERT_TRUE(EncodeTopicName("/a__b", kSchemaHash, &decoded));
    EXPECT_EQ("astra__a__b", decoded) << "the encoder maps it onto the nested name on purpose";
    ASSERT_TRUE(astra::rmw::cyclonedds::DecodeTopicName(decoded, &decoded));
    EXPECT_EQ("/a/b", decoded) << "decoding yields the canonical form, not the original spelling";
}

TEST(TopicNaming, RejectsNamesOutsideTheProtocolNamespace)
{
    std::string out = "untouched";
    EXPECT_EQ(ErrorCode::kInvalidArgument, astra::rmw::cyclonedds::DecodeTopicName("vehicle__state", &out).code)
        << "a name without the protocol prefix is not ours (a builtin topic, a foreign peer)";
    EXPECT_EQ("untouched", out);

    EXPECT_EQ(ErrorCode::kInvalidArgument, astra::rmw::cyclonedds::DecodeTopicName("DCPSPublication", &out).code);
    EXPECT_EQ(ErrorCode::kInvalidArgument, astra::rmw::cyclonedds::DecodeTopicName("astra__", &out).code)
        << "the prefix without a segment names nothing";
    EXPECT_EQ("untouched", out);

    const astra::rmw::Result null_out = astra::rmw::cyclonedds::DecodeTopicName("astra__x", nullptr);
    EXPECT_EQ(ErrorCode::kInvalidArgument, null_out.code);
    EXPECT_FALSE(null_out.message.empty());
    EXPECT_EQ("untouched", out);
}

