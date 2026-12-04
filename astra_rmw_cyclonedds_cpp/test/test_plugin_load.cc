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

#include "astra/rmw/backend.hpp"
#include "astra/rmw/backend_registry.hpp"
#include "astra/rmw/participant.hpp"
#include "astra/rmw/types.hpp"
#include "astra/rmw_cyclonedds/backend.hpp"

namespace
{

    using astra::rmw::Backend;
    using astra::rmw::BackendOptions;
    using astra::rmw::BackendRegistry;
    using astra::rmw::Participant;
    using astra::rmw::Result;
    // The plugin entry points are declared with C linkage inside astra::rmw.
    using astra::rmw::astra_rmw_backend_abi_version;
    using astra::rmw::astra_rmw_backend_create;

    // The path of the .so this build just produced, injected by CMake.
    constexpr char kPluginPath[] = ASTRA_RMW_CYCLONEDDS_PLUGIN_PATH;

} // namespace

// The plugin mechanism is real: dlopen the freshly built .so, verify its ABI, use
// it, unload it and load it again.
TEST(PluginLoad, LoadsOwnSharedObjectAndRunsIt)
{
    BackendRegistry& registry = BackendRegistry::Instance();
    ASSERT_TRUE(registry.UnloadAll()) << "the registry started dirty";

    const Result loaded = registry.LoadLibrary(kPluginPath);
    ASSERT_TRUE(loaded) << loaded.code_name() << ": " << loaded.message;

    Backend* backend = registry.Find(astra::rmw::cyclonedds::kBackendName);
    ASSERT_NE(nullptr, backend) << "the plugin did not register itself under '" << astra::rmw::cyclonedds::kBackendName
                                << "'";
    EXPECT_STREQ(astra::rmw::cyclonedds::kBackendName, backend->Name());

    BackendOptions options;
    options.domain = "71";
    ASSERT_TRUE(backend->Init(options));
    EXPECT_TRUE(backend->IsInitialized());

    std::unique_ptr<Participant> participant;
    const Result created = backend->CreateParticipant(&participant);
    ASSERT_TRUE(created) << created.code_name() << ": " << created.message;
    ASSERT_NE(nullptr, participant.get());
    EXPECT_EQ(std::string("71"), participant->Domain());

    participant.reset();
    ASSERT_TRUE(registry.UnloadAll());
    EXPECT_EQ(nullptr, registry.Find(astra::rmw::cyclonedds::kBackendName));

    // Loading again proves the previous UnloadAll really closed the registration
    // instead of leaving a half unloaded entry behind.
    const Result reloaded = registry.LoadLibrary(kPluginPath);
    EXPECT_TRUE(reloaded) << reloaded.code_name() << ": " << reloaded.message;
    EXPECT_NE(nullptr, registry.Find(astra::rmw::cyclonedds::kBackendName));
    EXPECT_TRUE(registry.UnloadAll());
}

// The other way in: link the .so and call the factory directly.
TEST(PluginLoad, DirectFactoryLinkingWorks)
{
    EXPECT_EQ(astra::rmw::kBackendAbiVersion, astra_rmw_backend_abi_version());

    std::unique_ptr<Backend> backend(astra_rmw_backend_create());
    ASSERT_NE(nullptr, backend);
    EXPECT_STREQ(astra::rmw::cyclonedds::kBackendName, backend->Name());
    EXPECT_FALSE(backend->IsInitialized());

    BackendOptions options;
    options.domain = "72";
    ASSERT_TRUE(backend->Init(options));
    EXPECT_TRUE(backend->IsInitialized());
    EXPECT_TRUE(backend->Init(options)) << "Init() must be idempotent";

    std::unique_ptr<Participant> participant;
    ASSERT_TRUE(backend->CreateParticipant(&participant));
    ASSERT_NE(nullptr, participant.get());
    EXPECT_EQ(std::string("72"), participant->Domain());

    participant.reset();
    EXPECT_TRUE(backend->Shutdown());
    EXPECT_FALSE(backend->IsInitialized());
    EXPECT_TRUE(backend->Shutdown()) << "Shutdown() must be idempotent";
}

TEST(PluginLoad, RejectsAnUnusableDomainThroughThePlugin)
{
    std::unique_ptr<Backend> backend(astra_rmw_backend_create());
    ASSERT_NE(nullptr, backend);

    BackendOptions options;
    options.domain = "not-a-domain";
    const Result result = backend->Init(options);
    EXPECT_EQ(astra::rmw::ErrorCode::kInvalidArgument, result.code);
    EXPECT_FALSE(result.message.empty());
    const std::string expected_prefix = std::string(astra::rmw::cyclonedds::kErrorPrefix) + ": ";
    EXPECT_EQ(0U, result.message.rfind(expected_prefix, 0))
        << "an error text must start with the module prefix: " << result.message;
    EXPECT_FALSE(backend->IsInitialized());
}
