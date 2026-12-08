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

#include "astra/rcutils/error_handling.hpp"
#include "astra/typesupport/idl_type_support_bridge.hpp"
#include "astra/typesupport/type_registry.hpp"
#include "astra/typesupport/type_support.hpp"

#include "astra/msg/v1/vehicle_state.hpp"
#include "astra/msg/v1/wheel_speed.hpp"

// The frozen contract of the code idl_msgs_gen emits: one IdlTypeSupportOps table per
// type, every pointer set, naming the type the generated header describes, and usable
// through the TypeSupportPtr adapter that astra_rclcpp hands to the runtime
// (docs/design/astra_typesupport.md §3.4, §9.10).
//
// The retired protobuf generator also registered its TypeSupportHandle from a static initializer;
// the IDL path deliberately does not (the registry of a deployed system is the
// <prefix>/share/astra/types tree of docs/09-type-registry.md), so the registration
// case below is explicit instead of asserted "before main()".

namespace
{

    using astra::msg::v1::VehicleState;
    using astra::msg::v1::WheelSpeed;
    using astra::typesupport::IdlTypeSupportOps;
    using astra::typesupport::TypeRegistry;
    using astra::typesupport::TypeSupportPtr;

    // The IDL fully qualified name, i.e. the DDS type_name of the type (a protobuf
    // message used dots, the IDL module separator is "::").
    constexpr const char kVehicleStateTypeName[] = "astra::msg::v1::VehicleState";
    constexpr const char kWheelSpeedTypeName[] = "astra::msg::v1::WheelSpeed";

    std::string error_message()
    {
        const astra_rcutils_error_state_t* state = astra_rcutils_get_error_state();
        return (state->message == nullptr) ? std::string() : std::string(state->message);
    }

    const IdlTypeSupportOps& vehicle_state_ops()
    {
        return *astra_idl_type_support_ops(static_cast<const VehicleState*>(nullptr));
    }

    const IdlTypeSupportOps& wheel_speed_ops()
    {
        return *astra_idl_type_support_ops(static_cast<const WheelSpeed*>(nullptr));
    }

} // namespace

TEST(IdlGeneratedSampleTest, EveryTablePointerIsSet)
{
    for (const IdlTypeSupportOps* ops : {&vehicle_state_ops(), &wheel_speed_ops()})
    {
        EXPECT_NE(nullptr, ops->type_name);
        EXPECT_NE(nullptr, ops->schema_hash);
        EXPECT_NE(nullptr, ops->serialize);
        EXPECT_NE(nullptr, ops->deserialize);
        EXPECT_NE(nullptr, ops->create_message);
        EXPECT_NE(nullptr, ops->destroy_message);
    }
}

TEST(IdlGeneratedSampleTest, TheTableNamesTheTypeItsHeaderDescribes)
{
    EXPECT_STREQ(kVehicleStateTypeName, vehicle_state_ops().type_name());
    EXPECT_STREQ(kWheelSpeedTypeName, wheel_speed_ops().type_name());

    // The header exposes the same identity through its descriptor hook, and the two
    // projections of one model must not disagree (docs/09-type-registry.md).
    const astra::typesupport::TypeDescriptor* descriptor =
        astra_idl_type_descriptor(static_cast<const VehicleState*>(nullptr));
    ASSERT_NE(nullptr, descriptor);
    EXPECT_STREQ(kVehicleStateTypeName, descriptor->full_name);
    EXPECT_STREQ(vehicle_state_ops().schema_hash(), descriptor->schema_hash);
    EXPECT_TRUE(astra::typesupport::is_valid_schema_hash(vehicle_state_ops().schema_hash()));
}

TEST(IdlGeneratedSampleTest, TwoTypesOfOneFileHaveTwoIdentities)
{
    // A second type is not a second spelling of the first: the schema hash is what
    // makes the wire identity unique (docs/02-wire-protocol.md §5).
    EXPECT_STRNE(vehicle_state_ops().schema_hash(), wheel_speed_ops().schema_hash());
}

TEST(IdlGeneratedSampleTest, RegisteredTypeSupportIsFoundInTheRegistry)
{
    astra_rcutils_reset_error_state();
    TypeRegistry::instance().clear();
    TypeSupportPtr support = astra::typesupport::make_idl_type_support(vehicle_state_ops());
    ASSERT_NE(nullptr, support);
    ASSERT_TRUE(astra::typesupport::register_type_support(support)) << error_message();
    EXPECT_TRUE(TypeRegistry::instance().has(kVehicleStateTypeName));
    EXPECT_EQ(support.get(), TypeRegistry::instance().find(kVehicleStateTypeName).get());
}

TEST(IdlGeneratedSampleTest, MatchesAcceptsItsOwnIdentity)
{
    TypeSupportPtr support = astra::typesupport::make_idl_type_support(vehicle_state_ops());
    ASSERT_NE(nullptr, support);
    EXPECT_TRUE(support->matches(kVehicleStateTypeName, vehicle_state_ops().schema_hash()));
    EXPECT_TRUE(support->matches(nullptr, nullptr));
    EXPECT_FALSE(support->matches(kWheelSpeedTypeName, nullptr));
    EXPECT_FALSE(support->matches(kVehicleStateTypeName, "ffffffffffffffffffffffffffffffff"));
}

TEST(IdlGeneratedSampleTest, EndToEndRoundTripThroughTheRegistry)
{
    astra_rcutils_reset_error_state();
    TypeRegistry::instance().register_type(astra::typesupport::make_idl_type_support(vehicle_state_ops()),
                                           nullptr);
    TypeSupportPtr support = TypeRegistry::instance().find(kVehicleStateTypeName);
    ASSERT_NE(nullptr, support);

    std::unique_ptr<void, astra::typesupport::MessageDeleter> message = support->create_message();
    ASSERT_NE(nullptr, message.get());
    VehicleState* typed = static_cast<VehicleState*>(message.get());
    typed->vehicle_id = "generated-sample";
    typed->speed_mps = 9.75;
    typed->stamp_ns = 42;
    typed->wheel_speeds = {0.5, 1.5};
    typed->payload = {0x00, 0xFF};

    std::vector<std::uint8_t> buffer;
    ASSERT_TRUE(support->serialize(message.get(), buffer)) << error_message();

    std::unique_ptr<void, astra::typesupport::MessageDeleter> parsed = support->create_message();
    ASSERT_NE(nullptr, parsed.get());
    ASSERT_TRUE(support->deserialize(buffer.data(), buffer.size(), parsed.get())) << error_message();

    const VehicleState* parsed_typed = static_cast<const VehicleState*>(parsed.get());
    EXPECT_EQ(typed->vehicle_id, parsed_typed->vehicle_id);
    EXPECT_DOUBLE_EQ(typed->speed_mps, parsed_typed->speed_mps);
    EXPECT_EQ(typed->stamp_ns, parsed_typed->stamp_ns);
    EXPECT_EQ(typed->wheel_speeds, parsed_typed->wheel_speeds);
    EXPECT_EQ(typed->payload, parsed_typed->payload);
}

TEST(IdlGeneratedSampleTest, RejectsAByteSequenceThatIsNotItsOwnEncoding)
{
    TypeSupportPtr support = astra::typesupport::make_idl_type_support(vehicle_state_ops());
    ASSERT_NE(nullptr, support);
    std::unique_ptr<void, astra::typesupport::MessageDeleter> message = support->create_message();
    ASSERT_NE(nullptr, message.get());
    const std::vector<std::uint8_t> garbage{0xFF, 0xFF, 0xFF};
    EXPECT_FALSE(support->deserialize(garbage.data(), garbage.size(), message.get()));
}
