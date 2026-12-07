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

#include <cstring>
#include <string>

#include "astra/rcl/context.hpp"
#include "astra/rcl/errors.hpp"
#include "astra/rcl/node.hpp"
#include "astra/rcl/publisher.hpp"
#include "astra/rcl/subscription.hpp"
#include "astra/rcl/types.hpp"

#include "idl_type_support.hpp"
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

    constexpr std::uint32_t kTestDomain = 93;

    class ContextTest : public ::testing::Test
    {
    protected:
        void SetUp() override
        {
            type_support_ = astra_rcl_test::Make<GearReport>(kVehicleStateTypeName, kVehicleStateSchemaHash);
            options_ = OptionsFor(kFakeBackendName, kFakeBackendPath, kTestDomain);
            ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_init_context(&context_, &options_)) << LastError();
        }

        void TearDown() override
        {
            static_cast<void>(astra_rcl_subscription_fini(&subscription_));
            static_cast<void>(astra_rcl_publisher_fini(&publisher_));
            static_cast<void>(astra_rcl_node_fini(&node_));
            static_cast<void>(astra_rcl_shutdown_context(&context_));
        }

        astra_rcl_init_options_t options_{};
        astra_rcl_context_t context_{};
        astra_rcl_node_t node_{};
        astra_rcl_publisher_t publisher_{};
        astra_rcl_subscription_t subscription_{};
        astra_rcl_message_type_support_t type_support_{};
    };

} // namespace

TEST(InitOptions, DefaultsAndFini)
{
    astra_rcl_init_options_t options;
    std::memset(&options, 0xAB, sizeof(options));
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_init_options_init(&options));
    EXPECT_STREQ(ASTRA_RCL_DEFAULT_BACKEND_NAME, options.backend_name);
    EXPECT_EQ(nullptr, options.backend_library_path);
    EXPECT_EQ(0U, options.domain_id);

    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_init_options_fini(&options));
    EXPECT_EQ(nullptr, options.backend_name);
    EXPECT_EQ(nullptr, options.backend_library_path);
    EXPECT_EQ(0U, options.domain_id);

    EXPECT_EQ(ASTRA_RCL_RET_INVALID_ARGUMENT, astra_rcl_init_options_init(nullptr));
    EXPECT_EQ(ASTRA_RCL_RET_INVALID_ARGUMENT, astra_rcl_init_options_fini(nullptr));
}

TEST_F(ContextTest, InitContextTwiceIsRejected)
{
    EXPECT_EQ(ASTRA_RCL_RET_ALREADY_INITIALIZED, astra_rcl_init_context(&context_, &options_));
    EXPECT_NE(std::string::npos, LastError().find("already initialized"));
    EXPECT_TRUE(astra_rcl_context_is_valid(&context_));
}

TEST_F(ContextTest, ShutdownIsRefusedWhileANodeIsAlive)
{
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_node_init(&node_, "lifecycle", "/rcl", &context_)) << LastError();

    EXPECT_EQ(ASTRA_RCL_RET_INVALID_STATE, astra_rcl_shutdown_context(&context_));
    EXPECT_NE(std::string::npos, LastError().find("still alive")) << "the error must name the reason: " << LastError();
    EXPECT_TRUE(astra_rcl_context_is_valid(&context_)) << "a refused shutdown must leave the context usable";

    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_node_fini(&node_));
    EXPECT_EQ(ASTRA_RCL_RET_OK, astra_rcl_shutdown_context(&context_)) << LastError();
    EXPECT_FALSE(astra_rcl_context_is_valid(&context_));
    EXPECT_EQ(ASTRA_RCL_RET_OK, astra_rcl_shutdown_context(&context_)) << "shutdown must be idempotent";
}

TEST_F(ContextTest, NodeRequiresAnInitializedContext)
{
    astra_rcl_context_t empty{};
    astra_rcl_node_t node{};
    EXPECT_EQ(ASTRA_RCL_RET_NOT_INITIALIZED, astra_rcl_node_init(&node, "n", "/", &empty));
    EXPECT_EQ(ASTRA_RCL_RET_INVALID_ARGUMENT, astra_rcl_node_init(nullptr, "n", "/", &context_));
    EXPECT_EQ(ASTRA_RCL_RET_INVALID_ARGUMENT, astra_rcl_node_init(&node, nullptr, "/", &context_));
    EXPECT_EQ(ASTRA_RCL_RET_INVALID_ARGUMENT, astra_rcl_node_init(&node, "", "/", &context_));
    EXPECT_EQ(ASTRA_RCL_RET_INVALID_ARGUMENT, astra_rcl_node_init(&node, "a/b", "/", &context_));
    EXPECT_EQ(ASTRA_RCL_RET_INVALID_ARGUMENT, astra_rcl_node_init(&node, "n", "rcl", &context_));
    EXPECT_NE(std::string::npos, LastError().find("must start with '/'"));
    EXPECT_EQ(nullptr, node.impl);
}

TEST_F(ContextTest, NodeNameAndNamespaceAreNormalized)
{
    astra_rcl_node_t root{};
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_node_init(&root, "root", nullptr, &context_)) << LastError();
    EXPECT_STREQ("/", astra_rcl_node_get_namespace(&root));
    EXPECT_STREQ("root", astra_rcl_node_get_name(&root));
    EXPECT_EQ(ASTRA_RCL_RET_OK, astra_rcl_node_fini(&root));

    astra_rcl_node_t trailing{};
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_node_init(&trailing, "trailing", "/rcl///", &context_)) << LastError();
    EXPECT_STREQ("/rcl", astra_rcl_node_get_namespace(&trailing));
    EXPECT_EQ(ASTRA_RCL_RET_OK, astra_rcl_node_fini(&trailing));

    EXPECT_EQ(nullptr, astra_rcl_node_get_name(nullptr));
    EXPECT_EQ(nullptr, astra_rcl_node_get_name(&root)) << "a finished node has no name";
}

TEST_F(ContextTest, NodeFiniFinishesItsEntities)
{
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_node_init(&node_, "owner", "/rcl", &context_));
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_publisher_init(&publisher_, &node_, &type_support_, "/rcl/owned", nullptr))
        << LastError();
    ASSERT_EQ(ASTRA_RCL_RET_OK,
              astra_rcl_subscription_init(&subscription_, &node_, &type_support_, "/rcl/owned", nullptr, 2))
        << LastError();

    GearReport message;
    message.gear = 3;
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_publish(&publisher_, &message)) << LastError();

    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_node_fini(&node_));
    EXPECT_EQ(nullptr, node_.impl);

    EXPECT_EQ(ASTRA_RCL_RET_NOT_INITIALIZED, astra_rcl_publish(&publisher_, &message))
        << "node_fini must finish the publishers it owns";
    bool taken = true;
    EXPECT_EQ(ASTRA_RCL_RET_NOT_INITIALIZED, astra_rcl_take(&subscription_, &message, &taken));
    EXPECT_FALSE(taken);

    // The handles are already "not initialized", so their own fini is a no-op.
    EXPECT_EQ(ASTRA_RCL_RET_OK, astra_rcl_publisher_fini(&publisher_));
    EXPECT_EQ(ASTRA_RCL_RET_OK, astra_rcl_subscription_fini(&subscription_));
}

TEST_F(ContextTest, PublisherInitValidatesItsArguments)
{
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_node_init(&node_, "publisher", "/rcl", &context_));

    EXPECT_EQ(ASTRA_RCL_RET_INVALID_ARGUMENT, astra_rcl_publisher_init(&publisher_, &node_, nullptr, "/t", nullptr));
    EXPECT_EQ(ASTRA_RCL_RET_INVALID_ARGUMENT,
              astra_rcl_publisher_init(&publisher_, &node_, &type_support_, "", nullptr));
    EXPECT_EQ(ASTRA_RCL_RET_INVALID_ARGUMENT,
              astra_rcl_publisher_init(&publisher_, &node_, &type_support_, "/t/", nullptr));

    astra_rcl_message_type_support_t short_hash = type_support_;
    short_hash.schema_hash = "0123456789abcdef";
    EXPECT_EQ(ASTRA_RCL_RET_INVALID_ARGUMENT,
              astra_rcl_publisher_init(&publisher_, &node_, &short_hash, "/t", nullptr));
    EXPECT_NE(std::string::npos, LastError().find("schema_hash"));

    astra_rcl_message_type_support_t uppercase = type_support_;
    uppercase.schema_hash = "0F1E2D3C4B5A69788796A5B4C3D2E1F0";
    EXPECT_FALSE(astra_rcl_message_type_support_is_valid(&uppercase));

    astra_rcl_message_type_support_t no_serialize = type_support_;
    no_serialize.serialize = nullptr;
    EXPECT_EQ(ASTRA_RCL_RET_INVALID_ARGUMENT,
              astra_rcl_publisher_init(&publisher_, &node_, &no_serialize, "/t", nullptr));

    astra_rcl_qos_t qos = astra_rcl_qos_default();
    qos.depth = 0;
    EXPECT_EQ(ASTRA_RCL_RET_INVALID_ARGUMENT,
              astra_rcl_publisher_init(&publisher_, &node_, &type_support_, "/t", &qos));
    EXPECT_NE(std::string::npos, LastError().find("qos"));

    qos = astra_rcl_qos_default();
    qos.deadline_ns = -1;
    EXPECT_EQ(ASTRA_RCL_RET_INVALID_ARGUMENT,
              astra_rcl_publisher_init(&publisher_, &node_, &type_support_, "/t", &qos));

    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_publisher_init(&publisher_, &node_, &type_support_, "/t", nullptr))
        << LastError();
    EXPECT_EQ(ASTRA_RCL_RET_ALREADY_INITIALIZED,
              astra_rcl_publisher_init(&publisher_, &node_, &type_support_, "/t2", nullptr));
    EXPECT_STREQ("/t", astra_rcl_publisher_get_topic_name(&publisher_));
}

TEST_F(ContextTest, SubscriptionCapacityMustBePositive)
{
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_node_init(&node_, "capacity", "/rcl", &context_));
    EXPECT_EQ(ASTRA_RCL_RET_INVALID_ARGUMENT,
              astra_rcl_subscription_init(&subscription_, &node_, &type_support_, "/t", nullptr, 0));
    EXPECT_NE(std::string::npos, LastError().find("capacity"));
    EXPECT_EQ(nullptr, subscription_.impl);
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_subscription_init(&subscription_, &node_, &type_support_, "/t", nullptr, 1))
        << LastError();
    EXPECT_STREQ("/t", astra_rcl_subscription_get_topic_name(&subscription_));
}

TEST_F(ContextTest, UseBeforeInitIsRejected)
{
    astra_rcl_publisher_t publisher{};
    astra_rcl_subscription_t subscription{};
    GearReport message;
    bool taken = true;

    EXPECT_EQ(ASTRA_RCL_RET_NOT_INITIALIZED, astra_rcl_publish(&publisher, &message))
        << "the state of the object is checked before its arguments";
    EXPECT_EQ(ASTRA_RCL_RET_NOT_INITIALIZED, astra_rcl_take(&subscription, &message, &taken));
    EXPECT_FALSE(taken) << "take must report taken == false on every failure";
    EXPECT_EQ(ASTRA_RCL_RET_INVALID_ARGUMENT, astra_rcl_publish(nullptr, &message));
    EXPECT_EQ(ASTRA_RCL_RET_INVALID_ARGUMENT, astra_rcl_take(nullptr, &message, &taken));

    // A null message is an argument error once the object is usable.
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_node_init(&node_, "args", "/rcl", &context_));
    ASSERT_EQ(ASTRA_RCL_RET_OK, astra_rcl_publisher_init(&publisher, &node_, &type_support_, "/rcl/args", nullptr))
        << LastError();
    EXPECT_EQ(ASTRA_RCL_RET_INVALID_ARGUMENT, astra_rcl_publish(&publisher, nullptr));
    ASSERT_EQ(ASTRA_RCL_RET_OK,
              astra_rcl_subscription_init(&subscription, &node_, &type_support_, "/rcl/args", nullptr, 2))
        << LastError();
    EXPECT_EQ(ASTRA_RCL_RET_INVALID_ARGUMENT, astra_rcl_take(&subscription, &message, nullptr));
    EXPECT_EQ(ASTRA_RCL_RET_INVALID_ARGUMENT, astra_rcl_take(&subscription, nullptr, &taken));
    EXPECT_EQ(ASTRA_RCL_RET_OK, astra_rcl_subscription_fini(&subscription));
    EXPECT_EQ(ASTRA_RCL_RET_OK, astra_rcl_publisher_fini(&publisher));
}

TEST_F(ContextTest, UnknownBackendNamesEveryAttemptedPath)
{
    astra_rcl_context_t context{};
    const astra_rcl_init_options_t options = OptionsFor("no_such_backend", nullptr, kTestDomain);
    EXPECT_EQ(ASTRA_RCL_RET_NOT_FOUND, astra_rcl_init_context(&context, &options));
    const std::string error = LastError();
    EXPECT_NE(std::string::npos, error.find("libastra_rmw_no_such_backend_cpp.so")) << error;
    EXPECT_NE(std::string::npos, error.find("tried:")) << error;
    EXPECT_EQ(nullptr, context.impl) << "a failed init must leave the handle untouched";

    astra_rcl_context_t explicit_context{};
    const astra_rcl_init_options_t explicit_options =
        OptionsFor("missing", "/nonexistent/libastra_rmw_missing_cpp.so", kTestDomain);
    EXPECT_EQ(ASTRA_RCL_RET_NOT_FOUND, astra_rcl_init_context(&explicit_context, &explicit_options));
    const std::string explicit_error = LastError();
    EXPECT_NE(std::string::npos, explicit_error.find("/nonexistent/libastra_rmw_missing_cpp.so")) << explicit_error;
}

TEST_F(ContextTest, PluginLoadedUnderAnotherNameIsReported)
{
    astra_rcl_context_t context{};
    // The fake plugin registers itself as "fake"; asking for another name must not
    // silently hand out a backend the caller did not ask for.
    const astra_rcl_init_options_t options = OptionsFor("cyclonedds", kFakeBackendPath, kTestDomain);
    EXPECT_EQ(ASTRA_RCL_RET_NOT_FOUND, astra_rcl_init_context(&context, &options));
    const std::string error = LastError();
    EXPECT_NE(std::string::npos, error.find("no backend named 'cyclonedds'")) << error;
    EXPECT_NE(std::string::npos, error.find("fake")) << error;
    EXPECT_EQ(nullptr, context.impl);
}