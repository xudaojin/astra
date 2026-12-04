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

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <thread>

#include "astra/rcl/context.hpp"
#include "astra/rcl/errors.hpp"
#include "astra/rcl/guard_condition.hpp"
#include "astra/rcl/node.hpp"
#include "astra/rcl/publisher.hpp"
#include "astra/rcl/subscription.hpp"
#include "astra/rcl/wait_set.hpp"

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

    constexpr std::uint32_t kTestDomain = 95;
    constexpr char kTopic[] = "/rcl/wait";
    constexpr std::int64_t kPollNs = 4000000000LL;

    class WaitSetTest : public ::testing::Test
    {
    protected:
        void SetUp() override
        {
            type_support_ = astra_rcl_test::Make<GearReport>(kVehicleStateTypeName, kVehicleStateSchemaHash);
            options_ = OptionsFor(kFakeBackendName, kFakeBackendPath, kTestDomain);
            ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_init_context(&context_, &options_)) << LastError();
            ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_node_init(&node_, "waitset", "/rcl", &context_)) << LastError();
            ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_publisher_init(&publisher_, &node_, &type_support_, kTopic, nullptr))
                << LastError();
            ASSERT_EQ(ASTRA_RCL_RET_OK,
                      astra_rcl_subscription_init(&subscription_, &node_, &type_support_, kTopic, nullptr, 4))
                << LastError();
        }

        void TearDown() override
        {
            static_cast<void>(astra_rcl_wait_set_fini(&wait_set_));
            static_cast<void>(astra_rcl_guard_condition_fini(&guard_));
            static_cast<void>(astra_rcl_subscription_fini(&subscription_));
            static_cast<void>(astra_rcl_publisher_fini(&publisher_));
            static_cast<void>(astra_rcl_node_fini(&node_));
            static_cast<void>(astra_rcl_shutdown_context(&context_));
        }

        void Publish()
        {
            GearReport message;
            message.set_gear(1);
            ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_publish(&publisher_, &message)) << LastError();
        }

        astra_rcl_init_options_t options_{};
        astra_rcl_context_t context_{};
        astra_rcl_node_t node_{};
        astra_rcl_publisher_t publisher_{};
        astra_rcl_subscription_t subscription_{};
        astra_rcl_wait_set_t wait_set_{};
        astra_rcl_guard_condition_t guard_{};
        astra_rcl_message_type_support_t type_support_{};
    };

} // namespace

TEST_F(WaitSetTest, InitRejectsWhatCouldNeverWake)
{
    astra_rcl_wait_set_t empty_caps{};
    EXPECT_EQ(ASTRA_RCL_RET_INVALID_ARGUMENT, astra_rcl_wait_set_init(&empty_caps, &context_, 0, 0));
    EXPECT_EQ(ASTRA_RCL_RET_INVALID_ARGUMENT, astra_rcl_wait_set_init(nullptr, &context_, 1, 0));
    EXPECT_EQ(ASTRA_RCL_RET_INVALID_ARGUMENT, astra_rcl_wait_set_init(&empty_caps, nullptr, 1, 1));
    astra_rcl_context_t empty_context{};
    EXPECT_EQ(ASTRA_RCL_RET_NOT_INITIALIZED, astra_rcl_wait_set_init(&empty_caps, &empty_context, 1, 1));
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_wait_set_init(&wait_set_, &context_, 1, 0)) << LastError();
    EXPECT_EQ(ASTRA_RCL_RET_ALREADY_INITIALIZED, astra_rcl_wait_set_init(&wait_set_, &context_, 1, 0));
}

TEST_F(WaitSetTest, TimeoutIsReportedWithoutAnErrorState)
{
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_wait_set_init(&wait_set_, &context_, 1, 0));
    bool added = false;
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_wait_set_add_subscription(&wait_set_, &subscription_, &added)) << LastError();
    EXPECT_TRUE(added);

    std::size_t ready_count = 1234;
    const auto started = std::chrono::steady_clock::now();
    EXPECT_EQ(ASTRA_RCL_RET_TIMEOUT, astra_rcl_wait(&wait_set_, 20000000LL /* 20 ms */, &ready_count));
    const auto elapsed = std::chrono::steady_clock::now() - started;
    EXPECT_EQ(0U, ready_count);
    EXPECT_GE(elapsed, std::chrono::milliseconds(15));
    EXPECT_STREQ("", astra_rcl_get_error_string()) << "a timeout is not a failure";
}

TEST_F(WaitSetTest, DataWakesTheWait)
{
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_wait_set_init(&wait_set_, &context_, 1, 0));
    bool added = false;
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_wait_set_add_subscription(&wait_set_, &subscription_, &added));

    Publish();
    std::size_t ready_count = 0;
    EXPECT_EQ(ASTRA_RCL_RET_OK, astra_rcl_wait(&wait_set_, kPollNs, &ready_count)) << LastError();
    EXPECT_EQ(1U, ready_count);
}

TEST_F(WaitSetTest, TriggerBeforeTheWaitIsNotLost)
{
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_wait_set_init(&wait_set_, &context_, 1, 1));
    bool added = false;
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_wait_set_add_subscription(&wait_set_, &subscription_, &added));
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_guard_condition_init(&guard_, nullptr, nullptr));
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_wait_set_add_guard_condition(&wait_set_, &guard_, &added)) << LastError();
    EXPECT_TRUE(added);
    EXPECT_FALSE(astra_rcl_guard_condition_is_triggered(&guard_));

    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_guard_condition_trigger(&guard_)) << LastError();
    EXPECT_TRUE(astra_rcl_guard_condition_is_triggered(&guard_));

    std::size_t ready_count = 0;
    EXPECT_EQ(ASTRA_RCL_RET_OK, astra_rcl_wait(&wait_set_, kPollNs, &ready_count)) << LastError();
    EXPECT_EQ(1U, ready_count);
    EXPECT_FALSE(astra_rcl_guard_condition_is_triggered(&guard_)) << "a wait consumes the pending trigger";

    // ... and therefore the next wait times out again.
    EXPECT_EQ(ASTRA_RCL_RET_TIMEOUT, astra_rcl_wait(&wait_set_, 10000000LL, &ready_count));
    EXPECT_EQ(0U, ready_count);
}

TEST_F(WaitSetTest, TriggerFromAnotherThreadReleasesABlockedWait)
{
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_wait_set_init(&wait_set_, &context_, 1, 1));
    bool added = false;
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_wait_set_add_subscription(&wait_set_, &subscription_, &added));
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_guard_condition_init(&guard_, nullptr, nullptr));
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_wait_set_add_guard_condition(&wait_set_, &guard_, &added));

    std::atomic<bool> triggered{false};
    std::thread trigger_thread(
        [&]()
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            triggered.store(astra_rcl_guard_condition_trigger(&guard_) == ASTRA_RCL_RET_OK);
        });

    std::size_t ready_count = 0;
    const astra_rcl_ret_t status = astra_rcl_wait(&wait_set_, -1, &ready_count);
    trigger_thread.join();
    ASSERT_TRUE(triggered.load()) << "the trigger failed: " << LastError();
    EXPECT_EQ(ASTRA_RCL_RET_OK, status) << LastError();
    EXPECT_EQ(1U, ready_count);
}

TEST_F(WaitSetTest, SecondConcurrentWaitIsRejected)
{
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_wait_set_init(&wait_set_, &context_, 1, 1));
    bool added = false;
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_wait_set_add_subscription(&wait_set_, &subscription_, &added));
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_guard_condition_init(&guard_, nullptr, nullptr));
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_wait_set_add_guard_condition(&wait_set_, &guard_, &added));

    std::atomic<bool> first_finished{false};
    std::atomic<astra_rcl_ret_t> first_status{ASTRA_RCL_RET_ERROR};
    std::thread waiter(
        [&]()
        {
            std::size_t ready_count = 0;
            first_status.store(astra_rcl_wait(&wait_set_, -1, &ready_count));
            first_finished.store(true);
        });

    // Give the waiter the time to enter wait, then collide with it.
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    std::size_t ready_count = 0;
    EXPECT_EQ(ASTRA_RCL_RET_INVALID_STATE, astra_rcl_wait(&wait_set_, 0, &ready_count));
    EXPECT_NE(std::string::npos, LastError().find("already inside"));

    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_guard_condition_trigger(&guard_));
    waiter.join();
    EXPECT_TRUE(first_finished.load());
    EXPECT_EQ(ASTRA_RCL_RET_OK, first_status.load());
}

TEST_F(WaitSetTest, ClearForgetsEveryEntity)
{
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_wait_set_init(&wait_set_, &context_, 1, 1));
    bool added = false;
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_wait_set_add_subscription(&wait_set_, &subscription_, &added));
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_wait_set_clear(&wait_set_)) << LastError();

    std::size_t ready_count = 0;
    EXPECT_EQ(ASTRA_RCL_RET_TIMEOUT, astra_rcl_wait(&wait_set_, 10000000LL, &ready_count))
        << "nothing is registered any more";

    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_wait_set_add_subscription(&wait_set_, &subscription_, &added))
        << "a cleared wait set accepts the same subscription again";
    EXPECT_TRUE(added);
}

TEST_F(WaitSetTest, CapsAndDuplicatesAreRejected)
{
    astra_rcl_wait_set_t one_slot{};
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_wait_set_init(&one_slot, &context_, 1, 0));

    bool added = false;
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_wait_set_add_subscription(&one_slot, &subscription_, &added));
    EXPECT_TRUE(added);

    added = true;
    EXPECT_EQ(ASTRA_RCL_RET_ALREADY_EXISTS, astra_rcl_wait_set_add_subscription(&one_slot, &subscription_, &added));
    EXPECT_FALSE(added);

    astra_rcl_subscription_t second{};
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_subscription_init(&second, &node_, &type_support_, kTopic, nullptr, 2))
        << LastError();
    added = true;
    EXPECT_EQ(ASTRA_RCL_RET_INVALID_ARGUMENT, astra_rcl_wait_set_add_subscription(&one_slot, &second, &added));
    EXPECT_FALSE(added);
    EXPECT_NE(std::string::npos, LastError().find("cap"));
    EXPECT_EQ(ASTRA_RCL_RET_OK, astra_rcl_subscription_fini(&second));
    EXPECT_EQ(ASTRA_RCL_RET_OK, astra_rcl_wait_set_fini(&one_slot));
}

TEST_F(WaitSetTest, InfiniteWaitWithoutEntitiesIsRejected)
{
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_wait_set_init(&wait_set_, &context_, 1, 0));
    std::size_t ready_count = 0;
    EXPECT_EQ(ASTRA_RCL_RET_INVALID_ARGUMENT, astra_rcl_wait(&wait_set_, -1, &ready_count));
    EXPECT_NE(std::string::npos, LastError().find("infinite"));
    EXPECT_EQ(ASTRA_RCL_RET_INVALID_ARGUMENT, astra_rcl_wait(&wait_set_, 0, nullptr));
}

// A wait set that watches only guard conditions is a first class use case: the
// context given to init is what the middleware wait source is created from, so no
// subscription has to "establish" the wait set first.
TEST_F(WaitSetTest, GuardOnlyWaitSetTimesOutAndWakesOnTrigger)
{
    astra_rcl_wait_set_t guard_only{};
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_wait_set_init(&guard_only, &context_, 0, 1)) << LastError();
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_guard_condition_init(&guard_, nullptr, nullptr));

    bool added = false;
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_wait_set_add_guard_condition(&guard_only, &guard_, &added)) << LastError();
    EXPECT_TRUE(added);

    // 1) nothing triggered: the wait expires.
    std::size_t ready_count = 1234;
    EXPECT_EQ(ASTRA_RCL_RET_TIMEOUT, astra_rcl_wait(&guard_only, 20000000LL, &ready_count)) << LastError();
    EXPECT_EQ(0U, ready_count);
    EXPECT_STREQ("", astra_rcl_get_error_string());

    // 2) a trigger from another thread releases a blocking wait.
    std::atomic<bool> triggered{false};
    std::thread trigger_thread(
        [&]()
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            triggered.store(astra_rcl_guard_condition_trigger(&guard_) == ASTRA_RCL_RET_OK);
        });
    ready_count = 0;
    const astra_rcl_ret_t status = astra_rcl_wait(&guard_only, -1, &ready_count);
    trigger_thread.join();
    ASSERT_TRUE(triggered.load()) << LastError();
    EXPECT_EQ(ASTRA_RCL_RET_OK, status) << LastError();
    EXPECT_EQ(1U, ready_count);

    // 3) the trigger was consumed, so the next wait expires again.
    EXPECT_EQ(ASTRA_RCL_RET_TIMEOUT, astra_rcl_wait(&guard_only, 10000000LL, &ready_count));
    EXPECT_EQ(0U, ready_count);
    EXPECT_EQ(ASTRA_RCL_RET_OK, astra_rcl_wait_set_fini(&guard_only));
}

// A wait set is bound to the context it was created in: an entity of another
// context is refused instead of silently never becoming ready.
TEST_F(WaitSetTest, EntityFromAnotherContextIsRejected)
{
    astra_rcl_context_t other_context{};
    const astra_rcl_init_options_t other_options = OptionsFor(kFakeBackendName, kFakeBackendPath, kTestDomain);
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_init_context(&other_context, &other_options)) << LastError();
    astra_rcl_node_t other_node{};
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_node_init(&other_node, "other", "/rcl", &other_context)) << LastError();
    astra_rcl_subscription_t other_subscription{};
    ASSERT_EQ(ASTRA_RCL_RET_OK,
              astra_rcl_subscription_init(&other_subscription, &other_node, &type_support_, kTopic, nullptr, 2))
        << LastError();

    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_wait_set_init(&wait_set_, &context_, 1, 0));
    bool added = true;
    EXPECT_EQ(ASTRA_RCL_RET_INVALID_ARGUMENT,
              astra_rcl_wait_set_add_subscription(&wait_set_, &other_subscription, &added));
    EXPECT_FALSE(added);
    EXPECT_NE(std::string::npos, LastError().find("another context")) << LastError();

    EXPECT_EQ(ASTRA_RCL_RET_OK, astra_rcl_subscription_fini(&other_subscription));
    EXPECT_EQ(ASTRA_RCL_RET_OK, astra_rcl_node_fini(&other_node));
    EXPECT_EQ(ASTRA_RCL_RET_OK, astra_rcl_shutdown_context(&other_context));
}

TEST_F(WaitSetTest, FiniIsIdempotentAndDoesNotTouchTheEntities)
{
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_wait_set_init(&wait_set_, &context_, 1, 0));
    bool added = false;
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_wait_set_add_subscription(&wait_set_, &subscription_, &added));
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_wait_set_fini(&wait_set_));
    EXPECT_EQ(ASTRA_RCL_RET_OK, astra_rcl_wait_set_fini(&wait_set_));

    // The subscription it watched is untouched and still usable.
    Publish();
    GearReport message;
    bool taken = false;
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_take(&subscription_, &message, &taken)) << LastError();
    EXPECT_TRUE(taken);
    EXPECT_EQ(1U, message.gear());
}