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

#include <chrono>
#include <cstddef>
#include <string>
#include <thread>

#include "astra/rcl/context.hpp"
#include "astra/rcl/errors.hpp"
#include "astra/rcl/node.hpp"
#include "astra/rcl/publisher.hpp"
#include "astra/rcl/subscription.hpp"

#include "protobuf_type_support.hpp"
#include "rcl_test_support.hpp"

namespace
{

    using astra_rcl_test::GearReport;
    using astra_rcl_test::kFakeBackendName;
    using astra_rcl_test::kFakeBackendPath;
    using astra_rcl_test::kVehicleStateSchemaHash;
    using astra_rcl_test::kVehicleStateTypeName;
    using astra_rcl_test::LastError;
    using astra_rcl_test::OptionsFor;

    constexpr std::uint32_t kTestDomain = 96;
    constexpr char kTopic[] = "/rcl/matched";

    class PublisherMatchedSubscriptionsTest : public ::testing::Test
    {
    protected:
        void SetUp() override
        {
            type_support_ = astra_rcl_test::Make<GearReport>(kVehicleStateTypeName, kVehicleStateSchemaHash);
            const astra_rcl_init_options_t options = OptionsFor(kFakeBackendName, kFakeBackendPath, kTestDomain);
            ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_init_context(&context_, &options)) << LastError();
            ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_node_init(&node_, "matched", "/rcl", &context_)) << LastError();
        }

        void TearDown() override
        {
            static_cast<void>(astra_rcl_subscription_fini(&subscription_));
            static_cast<void>(astra_rcl_publisher_fini(&publisher_));
            static_cast<void>(astra_rcl_node_fini(&node_));
            static_cast<void>(astra_rcl_shutdown_context(&context_));
        }

        astra_rcl_context_t context_{};
        astra_rcl_node_t node_{};
        astra_rcl_publisher_t publisher_{};
        astra_rcl_subscription_t subscription_{};
        astra_rcl_message_type_support_t type_support_{};
    };

} // namespace

TEST_F(PublisherMatchedSubscriptionsTest, NullAndUninitializedReturnZeroWithAnErrorState)
{
    astra_rcl_publisher_t empty{};

    EXPECT_EQ(0U, astra_rcl_publisher_get_matched_subscriptions(nullptr));
    const std::string null_error = LastError();
    EXPECT_FALSE(null_error.empty()) << "a null handle must explain itself";
    EXPECT_NE(std::string::npos, null_error.find("publisher_get_matched_subscriptions")) << null_error;

    EXPECT_EQ(0U, astra_rcl_publisher_get_matched_subscriptions(&empty));
    const std::string empty_error = LastError();
    EXPECT_FALSE(empty_error.empty()) << "an uninitialized handle must explain itself";
    EXPECT_NE(std::string::npos, empty_error.find("not initialized")) << empty_error;
}

TEST_F(PublisherMatchedSubscriptionsTest, CountsTheSubscriptionsMatchedOnItsTopic)
{
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_publisher_init(&publisher_, &node_, &type_support_, kTopic, nullptr))
        << LastError();
    EXPECT_EQ(0U, astra_rcl_publisher_get_matched_subscriptions(&publisher_)) << "nothing subscribes yet";

    // A subscription on another topic must not be counted.
    astra_rcl_subscription_t elsewhere{};
    ASSERT_EQ(ASTRA_RCL_RET_OK,
              astra_rcl_subscription_init(&elsewhere, &node_, &type_support_, "/rcl/elsewhere", nullptr, 2))
        << LastError();
    EXPECT_EQ(0U, astra_rcl_publisher_get_matched_subscriptions(&publisher_));

    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_subscription_init(&subscription_, &node_, &type_support_, kTopic, nullptr, 2))
        << LastError();
    EXPECT_EQ(1U, astra_rcl_publisher_get_matched_subscriptions(&publisher_))
        << "the peer subscription on the same topic must be reported";

    EXPECT_EQ(ASTRA_RCL_RET_OK, astra_rcl_subscription_fini(&subscription_));
    EXPECT_EQ(0U, astra_rcl_publisher_get_matched_subscriptions(&publisher_)) << "the count follows the live entities";

    EXPECT_EQ(ASTRA_RCL_RET_OK, astra_rcl_subscription_fini(&elsewhere));
    EXPECT_EQ(ASTRA_RCL_RET_OK, astra_rcl_publisher_fini(&publisher_));
    EXPECT_EQ(0U, astra_rcl_publisher_get_matched_subscriptions(&publisher_))
        << "a finished publisher reports 0 (and sets the error state)";
    EXPECT_FALSE(LastError().empty());
}
