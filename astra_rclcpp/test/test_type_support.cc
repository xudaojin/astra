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
// Type support lookup: the ADL hook of generated code, the TypeRegistry fallback
// and the error path (docs/design/astra_rclcpp.md §3.9).

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <type_traits>

#include "adl_only.pb.h"
#include "rclcpp_test.pb.h"
#include "rclcpp_test_support.hpp"

// The hook astra_idl generated code provides: an inline overload in the message
// namespace, found by argument dependent lookup. This package has no generated
// metadata, so this overload is the only source of its TypeSupport.
namespace astra
{
    namespace test
    {
        namespace rclcpp
        {
            namespace adl
            {

                inline ::astra::typesupport::TypeSupportPtr astra_msg_type_support(HandHooked*)
                {
                    static const ::astra::typesupport::TypeSupportPtr support =
                        std::make_shared<::astra::typesupport::ProtobufTypeSupport<HandHooked>>(
                            "astra.test.rclcpp.adl.HandHooked", "00112233445566778899aabbccddeeff");
                    return support;
                }

            } // namespace adl
        } // namespace rclcpp
    } // namespace test
} // namespace astra

namespace
{

    using astra::rclcpp::Context;
    using astra::rclcpp::Node;
    using astra::rclcpp::QoS;
    using astra::rclcpp::RCLError;
    using astra::rclcpp::SingleThreadedExecutor;
    using astra::test::rclcpp::adl::HandHooked;
    using astra::test::rclcpp::adl::NotRegistered;
    using astra::test::rclcpp::v1::VehicleState;

    constexpr std::uint32_t kDomain = 9;

    // The detection the lookup is built on: the hand-written hook is visible to ADL,
    // a generated message without one is not.
    static_assert(astra::rclcpp::detail::HasAdlTypeSupport<HandHooked>::value,
                  "the hand-written ADL hook must be detected");
    static_assert(!astra::rclcpp::detail::HasAdlTypeSupport<VehicleState>::value,
                  "a message package without the hook must fall back to the registry");

    TEST(TypeSupport, AdlHookWins)
    {
        const astra::typesupport::TypeSupportPtr support = astra::rclcpp::type_support_of<HandHooked>();
        ASSERT_NE(support, nullptr);
        EXPECT_STREQ(support->type_name(), "astra.test.rclcpp.adl.HandHooked");
        EXPECT_STREQ(support->schema_hash(), "00112233445566778899aabbccddeeff");
    }

    TEST(TypeSupport, GeneratedMessageResolvesThroughTheRegistry)
    {
        const astra::typesupport::TypeSupportPtr support = astra::rclcpp::type_support_of<VehicleState>();
        ASSERT_NE(support, nullptr);
        EXPECT_STREQ(support->type_name(), "astra.test.rclcpp.v1.VehicleState");
        EXPECT_EQ(std::string(support->schema_hash()).size(), 32U);
    }

    TEST(TypeSupport, UnknownTypeThrowsWithALocatableMessage)
    {
        try
        {
            static_cast<void>(astra::rclcpp::type_support_of<NotRegistered>());
            FAIL() << "a message type without a TypeSupport must throw";
        }
        catch (const RCLError& error)
        {
            EXPECT_EQ(error.code(), ASTRA_RCL_RET_NOT_FOUND);
            EXPECT_NE(std::string(error.what()).find("astra.test.rclcpp.adl.NotRegistered"), std::string::npos)
                << error.what();
            EXPECT_NE(std::string(error.what()).find("astra_msg_type_support"), std::string::npos) << error.what();
        }
    }

    TEST(TypeSupport, ExplicitOverrideWinsOverTheLookup)
    {
        auto counting = astra_rclcpp_test::MakeCountingTypeSupport<VehicleState>();
        const astra::typesupport::TypeSupportPtr resolved = astra::rclcpp::resolve_type_support<VehicleState>(counting);
        EXPECT_EQ(resolved.get(), counting.get());
        const astra::typesupport::TypeSupportPtr fallback = astra::rclcpp::resolve_type_support<VehicleState>(nullptr);
        EXPECT_NE(fallback, nullptr);
        EXPECT_NE(fallback.get(), counting.get());
    }

    /// The only case that needs a participant. One participant per binary, torn down
    /// while the process is still fully alive: every participant creation is one more
    /// chance to collide on an ephemeral DDS port (see astra_rclcpp_test::MakeContext).
    class TypeSupportEntityTest : public ::testing::Test
    {
    protected:
        static void SetUpTestSuite() { context_ = astra_rclcpp_test::MakeContext(kDomain); }
        static void TearDownTestSuite() { context_.reset(); }

        static astra::rclcpp::Context::SharedPtr context_;
    };

    astra::rclcpp::Context::SharedPtr TypeSupportEntityTest::context_;

    /// A publisher/subscription pair for a type whose TypeSupport only the ADL hook
    /// knows: the whole pipeline works without astra_idl generated metadata.
    TEST_F(TypeSupportEntityTest, HandHookedTypePublishesAndSubscribes)
    {
        auto context = context_;
        auto node = Node::make_shared("adl_node", "/test", context);
        auto publisher = node->create_publisher<HandHooked>("/test/adl", QoS(10));

        std::atomic<int> received{0};
        double value = 0.0;
        auto subscription = node->create_subscription<HandHooked>(
            "/test/adl", QoS(10),
            [&](std::shared_ptr<const HandHooked> message)
            {
                value = message->value();
                received.fetch_add(1);
            },
            astra_rclcpp_test::IntraProcessSubscription());

        SingleThreadedExecutor executor(context);
        executor.add_node(node);

        HandHooked message;
        message.set_value(12.5);
        publisher->publish(message);
        ASSERT_TRUE(astra_rclcpp_test::SpinUntil(executor, [&received] { return received.load() == 1; }));
        EXPECT_DOUBLE_EQ(value, 12.5);
    }

} // namespace
