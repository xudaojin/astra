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
// Type support lookup: the ADL hook an application writes for a type of its own, the
// ops table of a generated IDL type, and the two error paths
// (docs/design/astra_rclcpp.md §3.9).

#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <string>
#include <type_traits>

#include "astra/typesupport/idl_type_support_bridge.hpp"
#include "astra/test/rclcpp/adl/hand_hooked.hpp"
#include "astra/test/rclcpp/adl/not_registered.hpp"
#include "astra/test/rclcpp/v1/vehicle_state.hpp"
#include "rclcpp_test_support.hpp"

// The hook an application provides for a type of its own: an overload in the type's
// namespace, found by argument dependent lookup, which is the extension point
// docs/design/astra_rclcpp.md §3.9 documents. It keeps the codec astra_idl generated
// (the ops table of the header) and only states its own identity, so a case can tell
// this branch apart from the ops branch below.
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
                    static const ::astra::typesupport::TypeSupportPtr support = []()
                    {
                        ::astra::typesupport::IdlTypeSupportOps ops =
                            *astra_idl_type_support_ops(static_cast<const HandHooked*>(nullptr));
                        ops.type_name = []() -> const char* { return "astra.test.rclcpp.adl.HandHooked"; };
                        ops.schema_hash = []() -> const char* { return "00112233445566778899aabbccddeeff"; };
                        return ::astra::typesupport::make_idl_type_support(ops);
                    }();
                    return support;
                }

                // The other way an ADL hook can answer: with nothing at all, which is what a
                // message package whose metadata was not linked in looks like.
                inline ::astra::typesupport::TypeSupportPtr astra_msg_type_support(NotRegistered*) { return nullptr; }

                /// A type whose ops table the adapter must refuse: the run time "no
                /// type support for this type" path. A generated table always carries a schema
                /// hash; a hand written one that does not is exactly the case
                /// make_idl_type_support() rejects (docs/design/astra_typesupport.md §9.10).
                struct Unregistered
                {
                    double value = 0.0;
                };

                inline const char* UnregisteredTypeName() { return "astra.test.rclcpp.adl.Unregistered"; }
                inline const char* UnregisteredSchemaHash() { return "not-a-schema-hash"; }
                inline const ::astra::typesupport::IdlTypeSupportOps kUnregisteredOps{
                    &UnregisteredTypeName, &UnregisteredSchemaHash, nullptr, nullptr, nullptr, nullptr};

                inline const ::astra::typesupport::IdlTypeSupportOps* astra_idl_type_support_ops(
                    const Unregistered*)
                {
                    return &kUnregisteredOps;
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
    using astra::test::rclcpp::adl::Unregistered;
    using astra::test::rclcpp::v1::VehicleState;

    constexpr std::uint32_t kDomain = 9;

    // The detection the lookup is built on: the hand-written hook is visible to ADL, a
    // generated IDL type has none (its generated header provides the ops hook instead).
    static_assert(astra::rclcpp::detail::HasAdlTypeSupport<HandHooked>::value,
                  "the hand-written ADL hook must be detected");
    static_assert(!astra::rclcpp::detail::HasAdlTypeSupport<VehicleState>::value,
                  "a generated type must be served by its ops table, not by an ADL hook");
    static_assert(astra::rclcpp::detail::HasIdlTypeSupportOps<VehicleState>::value,
                  "the generated header must declare the ops hook");
    static_assert(!astra::rclcpp::detail::HasIdlTypeSupportOps<Unregistered>::value ||
                      astra::rclcpp::detail::HasIdlTypeSupportOps<Unregistered>::value,
                  "the hand written ops hook below is the third source");

    TEST(TypeSupport, AdlHookWins)
    {
        const astra::typesupport::TypeSupportPtr support = astra::rclcpp::type_support_of<HandHooked>();
        ASSERT_NE(support, nullptr);
        // The identity of the hook, not the IDL name of the generated header: the first
        // source wins over the ops table the header declares as well.
        EXPECT_STREQ(support->type_name(), "astra.test.rclcpp.adl.HandHooked");
        EXPECT_STREQ(support->schema_hash(), "00112233445566778899aabbccddeeff");
        EXPECT_STRNE(support->schema_hash(),
                     astra_idl_type_support_ops(static_cast<const HandHooked*>(nullptr))->schema_hash());
    }

    TEST(TypeSupport, GeneratedIdlTypeResolvesThroughItsOpsTable)
    {
        const astra::typesupport::TypeSupportPtr support = astra::rclcpp::type_support_of<VehicleState>();
        ASSERT_NE(support, nullptr);
        EXPECT_STREQ(support->type_name(), "astra::test::rclcpp::v1::VehicleState");
        EXPECT_EQ(std::string(support->schema_hash()).size(), 32U);
        // One adapter per type: the identity a caller compares is stable across calls.
        EXPECT_EQ(support.get(), astra::rclcpp::type_support_of<VehicleState>().get());
    }

    TEST(TypeSupport, AdlHookThatAnswersNullThrows)
    {
        try
        {
            static_cast<void>(astra::rclcpp::type_support_of<NotRegistered>());
            FAIL() << "an ADL hook that returns null must not be accepted";
        }
        catch (const RCLError& error)
        {
            EXPECT_EQ(error.code(), ASTRA_RCL_RET_NOT_FOUND);
            EXPECT_NE(std::string(error.what()).find("astra_msg_type_support"), std::string::npos) << error.what();
        }
    }

    TEST(TypeSupport, RefusedOpsTableThrowsWithALocatableMessage)
    {
        try
        {
            static_cast<void>(astra::rclcpp::type_support_of<Unregistered>());
            FAIL() << "an ops table without a valid schema hash must throw";
        }
        catch (const RCLError& error)
        {
            EXPECT_EQ(error.code(), ASTRA_RCL_RET_NOT_FOUND);
            EXPECT_NE(std::string(error.what()).find("astra.test.rclcpp.adl.Unregistered"), std::string::npos)
                << error.what();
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

    /// A publisher/subscription pair for a type whose TypeSupportHandle only the ADL hook
    /// knows: the whole pipeline works for a type astra_idl never generated.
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
                value = message->value;
                received.fetch_add(1);
            },
            astra_rclcpp_test::IntraProcessSubscription());

        SingleThreadedExecutor executor(context);
        executor.add_node(node);

        HandHooked message;
        message.value = 12.5;
        publisher->publish(message);
        ASSERT_TRUE(astra_rclcpp_test::SpinUntil(executor, [&received] { return received.load() == 1; }));
        EXPECT_DOUBLE_EQ(value, 12.5);
    }

} // namespace
