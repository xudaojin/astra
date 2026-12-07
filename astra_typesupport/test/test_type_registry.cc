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
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "astra/rcutils/error_handling.hpp"
#include "astra/typesupport/type_registry.hpp"
#include "astra/typesupport/type_support.hpp"

namespace
{

    using astra::typesupport::MessageDeleter;
    using astra::typesupport::register_type_support;
    using astra::typesupport::TypeRegistry;
    using astra::typesupport::TypeSupportHandle;
    using astra::typesupport::TypeSupportPtr;

    constexpr const char kHashA[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
    constexpr const char kHashB[] = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
    constexpr const char kVehicleState[] = "astra.msg.v1.VehicleState";

    /// Carries identity only: the registry never serializes a message.
    class StubTypeSupport final : public TypeSupportHandle
    {
    public:
        StubTypeSupport(std::string name, std::string hash) : name_(std::move(name)), hash_(std::move(hash)) {}

        const char* type_name() const override { return name_.c_str(); }
        const char* schema_hash() const override { return hash_.c_str(); }

        bool serialize(const void*, std::vector<std::uint8_t>&) const override { return false; }

        bool deserialize(const std::uint8_t*, std::size_t, void*) const override { return false; }

        std::unique_ptr<void, MessageDeleter> create_message() const override
        {
            return std::unique_ptr<void, MessageDeleter>(nullptr, MessageDeleter());
        }

    private:
        std::string name_;
        std::string hash_;
    };

    TypeSupportPtr make_stub(const std::string& name, const std::string& hash)
    {
        return std::make_shared<StubTypeSupport>(name, hash);
    }

    std::string error_message()
    {
        const astra_rcutils_error_state_t* state = astra_rcutils_get_error_state();
        return (state->message == nullptr) ? std::string() : std::string(state->message);
    }

    class TypeRegistryTest : public ::testing::Test
    {
    protected:
        void SetUp() override
        {
            TypeRegistry::instance().clear();
            astra_rcutils_reset_error_state();
        }

        void TearDown() override { TypeRegistry::instance().clear(); }
    };

} // namespace

TEST_F(TypeRegistryTest, UnknownTypeIsAbsentInsteadOfThrowing)
{
    EXPECT_EQ(nullptr, TypeRegistry::instance().find("astra.msg.v1.Missing"));
    EXPECT_FALSE(TypeRegistry::instance().has("astra.msg.v1.Missing"));
    EXPECT_TRUE(TypeRegistry::instance().type_names().empty());
}

TEST_F(TypeRegistryTest, RegisterThenFindAndHas)
{
    TypeSupportPtr support = make_stub(kVehicleState, kHashA);
    std::string error = "untouched";

    ASSERT_TRUE(TypeRegistry::instance().register_type(support, &error));
    EXPECT_EQ("untouched", error); // success does not write to the error string

    EXPECT_TRUE(TypeRegistry::instance().has(kVehicleState));
    ASSERT_NE(nullptr, TypeRegistry::instance().find(kVehicleState));
    EXPECT_EQ(support.get(), TypeRegistry::instance().find(kVehicleState).get());
    EXPECT_STREQ(kVehicleState, TypeRegistry::instance().find(kVehicleState)->type_name());

    const std::vector<std::string> names = TypeRegistry::instance().type_names();
    ASSERT_EQ(1U, names.size());
    EXPECT_EQ(kVehicleState, names[0]);
}

TEST_F(TypeRegistryTest, SameNameSameHashIsIdempotentAndKeepsTheFirstInstance)
{
    TypeSupportPtr first = make_stub(kVehicleState, kHashA);
    TypeSupportPtr second = make_stub(kVehicleState, kHashA);
    std::string error;

    ASSERT_TRUE(TypeRegistry::instance().register_type(first, &error));
    EXPECT_TRUE(TypeRegistry::instance().register_type(second, &error));
    EXPECT_TRUE(error.empty());
    EXPECT_EQ(first.get(), TypeRegistry::instance().find(kVehicleState).get());
    EXPECT_EQ(1U, TypeRegistry::instance().type_names().size());
}

TEST_F(TypeRegistryTest, SameNameDifferentHashFailsAndNamesBothHashes)
{
    ASSERT_TRUE(TypeRegistry::instance().register_type(make_stub(kVehicleState, kHashA), nullptr));

    std::string error;
    EXPECT_FALSE(TypeRegistry::instance().register_type(make_stub(kVehicleState, kHashB), &error));
    EXPECT_NE(std::string::npos, error.find(kVehicleState));
    EXPECT_NE(std::string::npos, error.find(kHashA));
    EXPECT_NE(std::string::npos, error.find(kHashB));

    // The registry is unchanged.
    ASSERT_TRUE(TypeRegistry::instance().has(kVehicleState));
    EXPECT_STREQ(kHashA, TypeRegistry::instance().find(kVehicleState)->schema_hash());
}

TEST_F(TypeRegistryTest, TypeNamesAreSorted)
{
    ASSERT_TRUE(TypeRegistry::instance().register_type(make_stub("astra.msg.v1.C", kHashA), nullptr));
    ASSERT_TRUE(TypeRegistry::instance().register_type(make_stub("astra.msg.v1.A", kHashA), nullptr));
    ASSERT_TRUE(TypeRegistry::instance().register_type(make_stub("astra.msg.v1.B", kHashA), nullptr));

    const std::vector<std::string> names = TypeRegistry::instance().type_names();
    ASSERT_EQ(3U, names.size());
    EXPECT_EQ("astra.msg.v1.A", names[0]);
    EXPECT_EQ("astra.msg.v1.B", names[1]);
    EXPECT_EQ("astra.msg.v1.C", names[2]);
}

TEST_F(TypeRegistryTest, ClearReleasesAndAllowsARegistrationWithAnotherHash)
{
    ASSERT_TRUE(TypeRegistry::instance().register_type(make_stub(kVehicleState, kHashA), nullptr));

    TypeRegistry::instance().clear();
    EXPECT_FALSE(TypeRegistry::instance().has(kVehicleState));
    EXPECT_EQ(nullptr, TypeRegistry::instance().find(kVehicleState));
    EXPECT_TRUE(TypeRegistry::instance().type_names().empty());

    std::string error;
    ASSERT_TRUE(TypeRegistry::instance().register_type(make_stub(kVehicleState, kHashB), &error));
    EXPECT_STREQ(kHashB, TypeRegistry::instance().find(kVehicleState)->schema_hash());
}

TEST_F(TypeRegistryTest, RejectsNullAndMalformedTypeSupports)
{
    std::string error;
    EXPECT_FALSE(TypeRegistry::instance().register_type(nullptr, &error));
    EXPECT_FALSE(error.empty());

    error.clear();
    EXPECT_FALSE(TypeRegistry::instance().register_type(make_stub("", kHashA), &error));
    EXPECT_FALSE(error.empty());

    error.clear();
    EXPECT_FALSE(TypeRegistry::instance().register_type(make_stub(kVehicleState, "not-a-hash"), &error));
    EXPECT_NE(std::string::npos, error.find("not-a-hash"));

    EXPECT_FALSE(TypeRegistry::instance().has(kVehicleState));

    // A null error pointer is accepted everywhere.
    EXPECT_FALSE(TypeRegistry::instance().register_type(nullptr, nullptr));
    EXPECT_FALSE(TypeRegistry::instance().register_type(make_stub("", kHashA), nullptr));
    EXPECT_FALSE(TypeRegistry::instance().register_type(make_stub(kVehicleState, ""), nullptr));
}

TEST_F(TypeRegistryTest, RegisterTypeSupportReportsFailuresThroughTheErrorState)
{
    ASSERT_TRUE(register_type_support(make_stub(kVehicleState, kHashA)));
    EXPECT_TRUE(error_message().empty());

    EXPECT_FALSE(register_type_support(make_stub(kVehicleState, kHashB)));
    const std::string error = error_message();
    EXPECT_NE(std::string::npos, error.find("astra_typesupport"));
    EXPECT_NE(std::string::npos, error.find(kVehicleState));

    // The registry keeps the first registration after the rejected one.
    EXPECT_STREQ(kHashA, TypeRegistry::instance().find(kVehicleState)->schema_hash());
}

TEST_F(TypeRegistryTest, InstanceIsASingleProcessWideObject)
{
    EXPECT_EQ(&TypeRegistry::instance(), &TypeRegistry::instance());
}

TEST_F(TypeRegistryTest, ConcurrentRegistrationAndLookup)
{
    constexpr int kThreads = 4;
    constexpr int kIterations = 1000;
    std::atomic<int> failures{0};
    std::vector<std::thread> threads;
    threads.reserve(kThreads);

    for (int thread_index = 0; thread_index < kThreads; ++thread_index)
    {
        threads.emplace_back(
            [thread_index, &failures]()
            {
                const std::string name = "astra.msg.v1.Concurrent" + std::to_string(thread_index);
                for (int iteration = 0; iteration < kIterations; ++iteration)
                {
                    if (!TypeRegistry::instance().register_type(make_stub(name, kHashA), nullptr))
                    {
                        ++failures;
                    }
                    if (TypeRegistry::instance().find(name) == nullptr)
                    {
                        ++failures;
                    }
                    if (TypeRegistry::instance().has("astra.msg.v1.Unknown"))
                    {
                        ++failures;
                    }
                    if (TypeRegistry::instance().type_names().empty())
                    {
                        ++failures;
                    }
                }
            });
    }
    for (std::thread& thread : threads)
    {
        thread.join();
    }

    EXPECT_EQ(0, failures.load());
    EXPECT_EQ(static_cast<std::size_t>(kThreads), TypeRegistry::instance().type_names().size());
}
