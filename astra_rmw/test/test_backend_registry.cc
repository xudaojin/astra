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

#include <memory>
#include <string>
#include <vector>

#include "astra/rmw/backend.hpp"
#include "astra/rmw/backend_registry.hpp"
#include "astra/rmw/participant.hpp"
#include "astra/rmw/types.hpp"
#include "test/fake_backend.hpp"

#ifndef ASTRA_RMW_TEST_PLUGIN_PATH
#error "ASTRA_RMW_TEST_PLUGIN_PATH must be defined by CMake"
#endif
#ifndef ASTRA_RMW_ABI_MISMATCH_PLUGIN_PATH
#error "ASTRA_RMW_ABI_MISMATCH_PLUGIN_PATH must be defined by CMake"
#endif
#ifndef ASTRA_RMW_MISSING_SYMBOL_PLUGIN_PATH
#error "ASTRA_RMW_MISSING_SYMBOL_PLUGIN_PATH must be defined by CMake"
#endif

namespace
{

    using astra::rmw::Backend;
    using astra::rmw::BackendOptions;
    using astra::rmw::BackendRegistry;
    using astra::rmw::ErrorCode;
    using astra::rmw::Participant;
    using astra::rmw::Result;

    const char* const kPluginPath = ASTRA_RMW_TEST_PLUGIN_PATH;
    const char* const kAbiMismatchPluginPath = ASTRA_RMW_ABI_MISMATCH_PLUGIN_PATH;
    const char* const kMissingSymbolPluginPath = ASTRA_RMW_MISSING_SYMBOL_PLUGIN_PATH;
    const char* const kPluginBackendName = "astra_rmw_test_plugin";

    /// Every case starts and ends with an empty registry: the singleton is process
    /// wide and the cases must not depend on each other.
    class BackendRegistryTest : public ::testing::Test
    {
    protected:
        void SetUp() override
        {
            ASSERT_TRUE(BackendRegistry::Instance().UnloadAll());
            ASSERT_TRUE(BackendRegistry::Instance().Names().empty());
        }

        void TearDown() override { EXPECT_TRUE(BackendRegistry::Instance().UnloadAll()); }
    };

    bool MessageContains(const Result& result, const std::string& needle)
    {
        return result.message.find(needle) != std::string::npos;
    }

    TEST_F(BackendRegistryTest, RegisterFindAndNames)
    {
        BackendRegistry& registry = BackendRegistry::Instance();

        std::unique_ptr<Backend> backend = astra::rmw::fake::MakeFakeBackend();
        ASSERT_NE(nullptr, backend.get());
        const std::string name = backend->Name();

        const Result registered = registry.Register(name, std::move(backend));
        EXPECT_TRUE(registered) << registered.code_name() << ": " << registered.message;
        EXPECT_EQ(nullptr, backend.get()) << "Register() must take ownership";

        Backend* found = registry.Find(name);
        ASSERT_NE(nullptr, found);
        EXPECT_EQ(name, std::string(found->Name()));
        EXPECT_FALSE(found->IsInitialized());

        EXPECT_EQ(std::vector<std::string>{name}, registry.Names());
        EXPECT_EQ(nullptr, registry.Find("astra_no_such_backend"));
    }

    TEST_F(BackendRegistryTest, DuplicateRegistrationIsRefused)
    {
        BackendRegistry& registry = BackendRegistry::Instance();
        std::unique_ptr<Backend> first = astra::rmw::fake::MakeFakeBackend();
        const std::string name = first->Name();
        ASSERT_TRUE(registry.Register(name, std::move(first)));

        std::unique_ptr<Backend> second = astra::rmw::fake::MakeFakeBackend();
        void* const address = second.get();
        const Result duplicate = registry.Register(name, std::move(second));
        EXPECT_FALSE(duplicate);
        EXPECT_EQ(ErrorCode::kAlreadyExists, duplicate.code);
        EXPECT_FALSE(duplicate.message.empty());
        EXPECT_TRUE(MessageContains(duplicate, "astra_rmw: "));
        EXPECT_TRUE(MessageContains(duplicate, name));
        EXPECT_EQ(1u, registry.Names().size());
        EXPECT_NE(nullptr, registry.Find(name));
        (void)address;
    }

    TEST_F(BackendRegistryTest, InvalidRegistrationArguments)
    {
        BackendRegistry& registry = BackendRegistry::Instance();

        const Result null_backend = registry.Register("null", nullptr);
        EXPECT_EQ(ErrorCode::kInvalidArgument, null_backend.code);
        EXPECT_FALSE(null_backend.message.empty());

        std::unique_ptr<Backend> unnamed = astra::rmw::fake::MakeFakeBackend();
        const Result empty_name = registry.Register("", std::move(unnamed));
        EXPECT_EQ(ErrorCode::kInvalidArgument, empty_name.code);
        EXPECT_TRUE(registry.Names().empty());
    }

    TEST_F(BackendRegistryTest, UnloadAllDestroysEverythingAndIsIdempotent)
    {
        BackendRegistry& registry = BackendRegistry::Instance();
        ASSERT_TRUE(registry.Register("fake", astra::rmw::fake::MakeFakeBackend()));
        ASSERT_NE(nullptr, registry.Find("fake"));

        const Result unloaded = registry.UnloadAll();
        EXPECT_TRUE(unloaded) << unloaded.code_name() << ": " << unloaded.message;
        EXPECT_EQ(nullptr, registry.Find("fake"));
        EXPECT_TRUE(registry.Names().empty());

        EXPECT_TRUE(registry.UnloadAll()) << "UnloadAll() on an empty registry must be Ok";
    }

    TEST_F(BackendRegistryTest, LoadLibraryFailureNamesPathAndLoaderError)
    {
        BackendRegistry& registry = BackendRegistry::Instance();
        const std::string missing = "/nonexistent/astra_rmw_no_such_backend.so";

        const Result result = registry.LoadLibrary(missing);
        EXPECT_FALSE(result);
        EXPECT_EQ(ErrorCode::kNotFound, result.code) << result.code_name();
        EXPECT_TRUE(MessageContains(result, "astra_rmw: "));
        EXPECT_TRUE(MessageContains(result, missing)) << result.message;
        EXPECT_TRUE(MessageContains(result, "dlopen")) << result.message;
        // The loader text follows the path, so the message is longer than the path.
        EXPECT_GT(result.message.size(), missing.size() + std::string("astra_rmw: ").size());

        EXPECT_EQ(ErrorCode::kInvalidArgument, registry.LoadLibrary("").code);
        EXPECT_TRUE(registry.Names().empty());
    }

    TEST_F(BackendRegistryTest, LoadLibraryRegistersAPluginBackend)
    {
        BackendRegistry& registry = BackendRegistry::Instance();

        const Result loaded = registry.LoadLibrary(kPluginPath);
        ASSERT_TRUE(loaded) << loaded.code_name() << ": " << loaded.message;

        Backend* backend = registry.Find(kPluginBackendName);
        ASSERT_NE(nullptr, backend) << "the plugin backend is missing from the registry";
        EXPECT_EQ(std::string(kPluginBackendName), std::string(backend->Name()));
        EXPECT_FALSE(backend->IsInitialized());

        // It is a real backend: the interface calls reach the code inside the .so.
        BackendOptions options;
        const Result initialized = backend->Init(options);
        EXPECT_TRUE(initialized) << initialized.code_name() << ": " << initialized.message;
        EXPECT_TRUE(backend->IsInitialized());

        std::unique_ptr<Participant> participant;
        const Result created = backend->CreateParticipant(&participant);
        EXPECT_EQ(ErrorCode::kUnsupported, created.code) << created.code_name();
        EXPECT_EQ(nullptr, participant);

        // Loading the same path again must not double register or leak the handle.
        const Result twice = registry.LoadLibrary(kPluginPath);
        EXPECT_FALSE(twice);
        EXPECT_EQ(ErrorCode::kAlreadyExists, twice.code) << twice.code_name();
        EXPECT_EQ(1u, registry.Names().size());

        ASSERT_TRUE(registry.UnloadAll());
        EXPECT_EQ(nullptr, registry.Find(kPluginBackendName));

        // Reloading after UnloadAll proves the handle was actually closed.
        ASSERT_TRUE(registry.LoadLibrary(kPluginPath));
        EXPECT_NE(nullptr, registry.Find(kPluginBackendName));
    }

    TEST_F(BackendRegistryTest, AbiVersionMismatchIsRejected)
    {
        BackendRegistry& registry = BackendRegistry::Instance();

        const Result result = registry.LoadLibrary(kAbiMismatchPluginPath);
        EXPECT_FALSE(result);
        EXPECT_EQ(ErrorCode::kProtocolVersionMismatch, result.code) << result.code_name();
        EXPECT_TRUE(MessageContains(result, kAbiMismatchPluginPath)) << result.message;
        // Both numbers come from the constant, so the case survives an ABI bump (§3.7): the plugin
        // fixture reports one version ahead of this library.
        EXPECT_TRUE(MessageContains(result, "backend ABI version " + std::to_string(astra::rmw::kBackendAbiVersion + 1)))
            << result.message;
        EXPECT_TRUE(MessageContains(result, "requires " + std::to_string(astra::rmw::kBackendAbiVersion)))
            << result.message;
        EXPECT_TRUE(registry.Names().empty());
    }

    TEST_F(BackendRegistryTest, MissingSymbolIsRejectedWithoutBreakingTheRegistry)
    {
        BackendRegistry& registry = BackendRegistry::Instance();

        const Result result = registry.LoadLibrary(kMissingSymbolPluginPath);
        EXPECT_FALSE(result);
        EXPECT_EQ(ErrorCode::kBackendFailure, result.code) << result.code_name();
        EXPECT_TRUE(MessageContains(result, "astra_rmw_backend_abi_version")) << result.message;
        EXPECT_TRUE(MessageContains(result, kMissingSymbolPluginPath)) << result.message;
        EXPECT_TRUE(registry.Names().empty());

        // A failed load leaves the registry fully usable.
        ASSERT_TRUE(registry.LoadLibrary(kPluginPath));
        EXPECT_NE(nullptr, registry.Find(kPluginBackendName));
    }

} // namespace
