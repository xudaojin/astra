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

#include <dds/dds.h>

#include "astra/rmw/types.hpp"
#include "astra/rmw_cyclonedds/detail/endpoint_identity.hpp"

namespace
{

    using astra::rmw::ErrorCode;
    using astra::rmw::cyclonedds::ApplyEndpointIdentity;
    using astra::rmw::cyclonedds::DecodeEndpointIdentity;
    using astra::rmw::cyclonedds::DecodeEndpointIdentityOfQos;
    using astra::rmw::cyclonedds::EncodeEndpointIdentity;
    using astra::rmw::cyclonedds::kMaxEndpointIdentityLength;

    constexpr char kTypeName[] = "astra.msg.v1.VehicleState";
    constexpr char kSchemaHash[] = "0123456789abcdef0123456789abcdef";

    /// A qos owned by the test, so a case cannot leak one.
    class Qos
    {
    public:
        Qos() : qos_(dds_create_qos()) {}
        ~Qos() { dds_delete_qos(qos_); }

        Qos(const Qos&) = delete;
        Qos& operator=(const Qos&) = delete;

        dds_qos_t* get() const { return qos_; }

    private:
        dds_qos_t* qos_;
    };

} // namespace

// The format is part of the module contract: tools and other Astra processes parse it.
TEST(EndpointIdentity, EncodesTheDocumentedShape)
{
    bool truncated = true;
    const std::string encoded = EncodeEndpointIdentity(kTypeName, kSchemaHash, &truncated);
    EXPECT_EQ("astra:type=astra.msg.v1.VehicleState;schema=0123456789abcdef0123456789abcdef", encoded);
    EXPECT_FALSE(truncated);
}

TEST(EndpointIdentity, OmitsASchemaHashItDoesNotHave)
{
    bool truncated = true;
    const std::string encoded = EncodeEndpointIdentity(kTypeName, "", &truncated);
    EXPECT_EQ("astra:type=astra.msg.v1.VehicleState", encoded) << "the schema field is optional, not empty";
    EXPECT_FALSE(truncated);
}

TEST(EndpointIdentity, DecodesWhatItEncoded)
{
    std::string type_name;
    std::string schema_hash;
    const std::string encoded = EncodeEndpointIdentity(kTypeName, kSchemaHash, nullptr);
    ASSERT_TRUE(DecodeEndpointIdentity(encoded.data(), encoded.size(), &type_name, &schema_hash));
    EXPECT_EQ(std::string(kTypeName), type_name);
    EXPECT_EQ(std::string(kSchemaHash), schema_hash);

    // A field that is not there yields an empty value, not a failure.
    const std::string without_schema = EncodeEndpointIdentity(kTypeName, "", nullptr);
    ASSERT_TRUE(DecodeEndpointIdentity(without_schema.data(), without_schema.size(), &type_name, &schema_hash));
    EXPECT_EQ(std::string(kTypeName), type_name);
    EXPECT_TRUE(schema_hash.empty());
}

// USER_DATA belongs to every peer in the domain: a value that is not ours must be ignored
// instead of being misread as a business type.
TEST(EndpointIdentity, RejectsForeignUserData)
{
    std::string type_name = "untouched";
    std::string schema_hash = "untouched";
    const std::string foreign = "ros2:type=astra.msg.v1.VehicleState";
    EXPECT_FALSE(DecodeEndpointIdentity(foreign.data(), foreign.size(), &type_name, &schema_hash));
    EXPECT_TRUE(type_name.empty());
    EXPECT_TRUE(schema_hash.empty());

    EXPECT_FALSE(DecodeEndpointIdentity(nullptr, 0, &type_name, &schema_hash));
    EXPECT_FALSE(DecodeEndpointIdentity("", 0, &type_name, &schema_hash));
    EXPECT_TRUE(DecodeEndpointIdentity("astra:", 6, &type_name, &schema_hash))
        << "a value inside the namespace stays ours; it simply names no field";
    EXPECT_TRUE(type_name.empty());
    EXPECT_TRUE(schema_hash.empty());
}

TEST(EndpointIdentity, ToleratesFieldsItDoesNotKnow)
{
    // Forward compatibility: a later version may append fields, an older reader ignores them.
    const std::string payload = std::string("astra:type=") + kTypeName + ";schema=" + kSchemaHash + ";node=/planning";
    std::string type_name;
    std::string schema_hash;
    ASSERT_TRUE(DecodeEndpointIdentity(payload.data(), payload.size(), &type_name, &schema_hash));
    EXPECT_EQ(std::string(kTypeName), type_name);
    EXPECT_EQ(std::string(kSchemaHash), schema_hash);
}

// A long identity is truncated, never dropped silently, and never cut into something that
// decodes to a lie: a partial schema hash is worthless, so the whole field goes first.
TEST(EndpointIdentity, DropsTheSchemaBeforeCuttingTheTypeName)
{
    // 220 characters: with the schema field the value would be 271 bytes, more than the limit, but
    // the type name alone still fits (231 bytes).
    const std::string long_type(220, 'T');
    bool truncated = false;
    const std::string encoded = EncodeEndpointIdentity(long_type, kSchemaHash, &truncated);
    EXPECT_TRUE(truncated);
    EXPECT_LE(encoded.size(), kMaxEndpointIdentityLength);

    std::string type_name;
    std::string schema_hash;
    ASSERT_TRUE(DecodeEndpointIdentity(encoded.data(), encoded.size(), &type_name, &schema_hash));
    EXPECT_EQ(long_type, type_name) << "the type name still fits, so it stays complete";
    EXPECT_TRUE(schema_hash.empty()) << "a schema hash is either complete or absent";
}

TEST(EndpointIdentity, CutsTheTypeNameWhenEvenThatDoesNotFit)
{
    const std::string huge_type(400, 'U');
    bool truncated = false;
    const std::string encoded = EncodeEndpointIdentity(huge_type, kSchemaHash, &truncated);
    EXPECT_TRUE(truncated);
    EXPECT_EQ(kMaxEndpointIdentityLength, encoded.size());

    std::string type_name;
    std::string schema_hash;
    ASSERT_TRUE(DecodeEndpointIdentity(encoded.data(), encoded.size(), &type_name, &schema_hash));
    EXPECT_TRUE(schema_hash.empty());
    ASSERT_FALSE(type_name.empty()) << "the prefix has to survive, or the value would be unparsable";
    EXPECT_EQ(0U, huge_type.rfind(type_name, 0)) << "what is left is a prefix of the real type name";
    EXPECT_LT(type_name.size(), huge_type.size());
}

TEST(EndpointIdentity, WritesAndReadsTheUserDataOfAQos)
{
    const Qos qos;
    bool truncated = true;
    ASSERT_TRUE(ApplyEndpointIdentity(qos.get(), kTypeName, kSchemaHash, &truncated));
    EXPECT_FALSE(truncated);

    std::string type_name;
    std::string schema_hash;
    ASSERT_TRUE(DecodeEndpointIdentityOfQos(qos.get(), &type_name, &schema_hash));
    EXPECT_EQ(std::string(kTypeName), type_name);
    EXPECT_EQ(std::string(kSchemaHash), schema_hash);

    // A qos that carries no identity is the normal case for a peer of another middleware.
    const Qos plain;
    EXPECT_FALSE(DecodeEndpointIdentityOfQos(plain.get(), &type_name, &schema_hash));
    EXPECT_TRUE(type_name.empty());
    EXPECT_FALSE(DecodeEndpointIdentityOfQos(nullptr, &type_name, &schema_hash));
}

TEST(EndpointIdentity, RejectsAnInvalidQosOrTypeName)
{
    bool truncated = false;
    const astra::rmw::Result null_qos = ApplyEndpointIdentity(nullptr, kTypeName, kSchemaHash, &truncated);
    EXPECT_EQ(ErrorCode::kInvalidArgument, null_qos.code);
    EXPECT_FALSE(null_qos.message.empty());

    const Qos qos;
    const astra::rmw::Result empty_type = ApplyEndpointIdentity(qos.get(), "", kSchemaHash, &truncated);
    EXPECT_EQ(ErrorCode::kInvalidArgument, empty_type.code)
        << "an identity without a type name would be indistinguishable from no identity at all";
    EXPECT_FALSE(empty_type.message.empty());
}
