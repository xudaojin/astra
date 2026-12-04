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
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "astra/typesupport/type_registry.hpp"
#include "astra/typesupport/type_support.hpp"
#include "test/handwritten_generated_sample.hpp"
#include "vehicle_state.pb.h"

// This binary never clears the registry before the first test runs: the whole
// point is that the generated sample registered itself during static
// initialization, before main().

namespace
{

    using astra::msg::v1::VehicleState;
    using astra::typesupport::TypeRegistry;
    using astra::typesupport::TypeSupportPtr;

    constexpr const char kExpectedTypeName[] = "astra.msg.v1.VehicleState";

} // namespace

TEST(GeneratedSampleTest, RegistersItselfBeforeMainRuns)
{
    const TypeRegistry& registry = TypeRegistry::instance();
    EXPECT_TRUE(registry.has(kExpectedTypeName));

    TypeSupportPtr registered = registry.find(kExpectedTypeName);
    ASSERT_NE(nullptr, registered);
    EXPECT_STREQ(kExpectedTypeName, registered->type_name());
    EXPECT_STREQ(astra_generated::astra_msg_v1_VehicleState_type_name, registered->type_name());
    EXPECT_STREQ(astra_generated::astra_msg_v1_VehicleState_schema_hash, registered->schema_hash());
    EXPECT_TRUE(astra::typesupport::is_valid_schema_hash(registered->schema_hash()));
}

TEST(GeneratedSampleTest, AccessorIsASingletonSharedWithTheRegistry)
{
    TypeSupportPtr first = astra_generated::astra_msg_v1_VehicleState_type_support();
    TypeSupportPtr second = astra_generated::astra_msg_v1_VehicleState_type_support();

    ASSERT_NE(nullptr, first);
    EXPECT_EQ(first.get(), second.get());
    EXPECT_EQ(first.get(), TypeRegistry::instance().find(kExpectedTypeName).get());
}

TEST(GeneratedSampleTest, MatchesAcceptsItsOwnIdentity)
{
    TypeSupportPtr support = TypeRegistry::instance().find(kExpectedTypeName);
    ASSERT_NE(nullptr, support);
    EXPECT_TRUE(support->matches(kExpectedTypeName, astra_generated::astra_msg_v1_VehicleState_schema_hash));
    EXPECT_TRUE(support->matches(nullptr, nullptr));
    EXPECT_FALSE(support->matches(kExpectedTypeName, "ffffffffffffffffffffffffffffffff"));
}

TEST(GeneratedSampleTest, EndToEndRoundTripThroughTheRegistry)
{
    TypeSupportPtr support = TypeRegistry::instance().find(kExpectedTypeName);
    ASSERT_NE(nullptr, support);

    std::unique_ptr<void, astra::typesupport::MessageDeleter> message = support->create_message();
    ASSERT_NE(nullptr, message.get());
    auto* typed = dynamic_cast<VehicleState*>(static_cast<::google::protobuf::Message*>(message.get()));
    ASSERT_NE(nullptr, typed);
    typed->set_vehicle_id("generated-sample");
    typed->set_speed_mps(9.75);
    typed->set_stamp_ns(42);
    typed->add_wheel_speeds(0.5);
    typed->add_wheel_speeds(1.5);
    std::string binary;
    binary.push_back(static_cast<char>(0x00));
    binary.push_back(static_cast<char>(0xFF));
    typed->set_payload(binary);

    std::vector<std::uint8_t> buffer;
    ASSERT_TRUE(support->serialize(message.get(), buffer));
    EXPECT_EQ(typed->ByteSizeLong(), buffer.size());

    std::unique_ptr<void, astra::typesupport::MessageDeleter> parsed = support->create_message();
    ASSERT_NE(nullptr, parsed.get());
    ASSERT_TRUE(support->deserialize(buffer.data(), buffer.size(), parsed.get()));

    auto* parsed_typed = dynamic_cast<VehicleState*>(static_cast<::google::protobuf::Message*>(parsed.get()));
    ASSERT_NE(nullptr, parsed_typed);
    EXPECT_EQ(typed->SerializeAsString(), parsed_typed->SerializeAsString());
    EXPECT_EQ("generated-sample", parsed_typed->vehicle_id());
    EXPECT_EQ(2, parsed_typed->wheel_speeds_size());
    EXPECT_EQ(binary, parsed_typed->payload());
}

TEST(GeneratedSampleTest, RejectsAByteSequenceThatIsNotItsOwnEncoding)
{
    TypeSupportPtr support = TypeRegistry::instance().find(kExpectedTypeName);
    ASSERT_NE(nullptr, support);

    std::unique_ptr<void, astra::typesupport::MessageDeleter> message = support->create_message();
    ASSERT_NE(nullptr, message.get());
    const std::vector<std::uint8_t> garbage{0xFF, 0xFF, 0xFF};
    EXPECT_FALSE(support->deserialize(garbage.data(), garbage.size(), message.get()));
}
