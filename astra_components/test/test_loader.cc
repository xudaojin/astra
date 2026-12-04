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
// ComponentLoader: the plugin ABI (three symbols, version check), the defined
// duplicate-load behaviour, and the guaranteed unload order
// (docs/design/astra_components.md §3.4 and §4.4).

#include <gtest/gtest.h>

#include <memory>
#include <string>

#include "astra/components/component_loader.hpp"
#include "astra/components/component_registry.hpp"
#include "test/component_test_helpers.hpp"
#include "test/plugin/components_test_plugin.hpp"

namespace
{

    using astra::components::ComponentError;
    using astra::components::ComponentErrorCode;
    using astra::components::ComponentLibrary;
    using astra::components::ComponentLoader;
    using astra::components::ComponentRegistry;
    using astra_components_test::ExpectComponentError;

    constexpr char kPluginPath[] = ASTRA_COMPONENTS_TEST_PLUGIN_PATH;
    constexpr char kBadAbiPluginPath[] = ASTRA_COMPONENTS_TEST_BAD_ABI_PLUGIN_PATH;
    constexpr char kMissingSymbolsPluginPath[] = ASTRA_COMPONENTS_TEST_MISSING_SYMBOLS_PLUGIN_PATH;
    constexpr char kStaticPluginPath[] = ASTRA_COMPONENTS_TEST_STATIC_PLUGIN_PATH;
    constexpr char kMissingAbiSymbolPluginPath[] = ASTRA_COMPONENTS_TEST_MISSING_ABI_SYMBOL_PLUGIN_PATH;

    // Defined first on purpose: this library's component exists only as an
    // ASTRA_REGISTER_COMPONENT static registration, and a .so's initializers run
    // once per process (dlclose() keeps a library with GNU unique symbols mapped).
    TEST(ComponentLoader, StaticMacroRegistersWithoutTheHook)
    {
        ComponentLoader loader;
        ASSERT_FALSE(ComponentRegistry::instance().contains(astra_components_test::kStaticOnlyComponent));

        ComponentLibrary::SharedPtr library = loader.load(kStaticPluginPath);
        ASSERT_NE(library, nullptr);
        EXPECT_TRUE(ComponentRegistry::instance().contains(astra_components_test::kStaticOnlyComponent));

        std::shared_ptr<astra::components::Component> component =
            ComponentRegistry::instance().create(astra_components_test::kStaticOnlyComponent, nullptr);
        ASSERT_NE(component, nullptr);
        component.reset();

        library.reset();
        EXPECT_FALSE(ComponentRegistry::instance().contains(astra_components_test::kStaticOnlyComponent));
        EXPECT_FALSE(loader.is_mapped(kStaticPluginPath));
    }

    TEST(ComponentLoader, LoadsAPluginAndRegistersItsComponents)
    {
        ComponentLoader loader;
        ASSERT_FALSE(loader.is_mapped(kPluginPath));

        ComponentLibrary::SharedPtr library = loader.load(kPluginPath);
        ASSERT_NE(library, nullptr);
        EXPECT_EQ(library->path(), kPluginPath);
        EXPECT_EQ(library->name(), astra_components_test::kPluginLibraryName);
        EXPECT_EQ(library->abi_version(), ComponentLoader::kAbiVersion);
        EXPECT_TRUE(loader.is_mapped(kPluginPath));
        EXPECT_EQ(loader.mapped_count(), 1u);

        // The registrations from the plugin's static initializers are visible in this
        // process: the process-wide registry is shared (docs/03 D12).
        EXPECT_TRUE(ComponentRegistry::instance().contains(astra_components_test::kTalkerComponent));
        EXPECT_TRUE(ComponentRegistry::instance().contains(astra_components_test::kFailingComponent));
        // The hook only registers the conditional component when the program
        // registered its precondition; this test did not.
        EXPECT_FALSE(ComponentRegistry::instance().contains(astra_components_test::kSeesMainComponent));
    }

    TEST(ComponentLoader, DuplicateLoadReturnsTheSameLibraryObject)
    {
        ComponentLoader first_loader;
        ComponentLoader second_loader;
        ComponentLibrary::SharedPtr first = first_loader.load(kPluginPath);
        ComponentLibrary::SharedPtr second = second_loader.load(kPluginPath);
        ASSERT_NE(first, nullptr);
        ASSERT_NE(second, nullptr);
        EXPECT_EQ(first.get(), second.get());
        // One dlopen() per path, however many loaders ask for it.
        EXPECT_EQ(first_loader.mapped_count(), 1u);

        first.reset();
        EXPECT_TRUE(second_loader.is_mapped(kPluginPath));
        second.reset();
        EXPECT_FALSE(first_loader.is_mapped(kPluginPath));
        EXPECT_FALSE(ComponentRegistry::instance().contains(astra_components_test::kTalkerComponent));
    }

    TEST(ComponentLoader, MissingLibraryFailsAndLeavesNoHandle)
    {
        ComponentLoader loader;
        ExpectComponentError([&loader] { loader.load("/nonexistent/astra_components/libnope.so"); },
                             ComponentErrorCode::kLibraryLoadFailed);
        EXPECT_EQ(loader.mapped_count(), 0u);
    }

    TEST(ComponentLoader, MissingSymbolIsNamedAndReleasesTheHandle)
    {
        ComponentLoader loader;
        try
        {
            loader.load(kMissingSymbolsPluginPath);
            FAIL() << "loading a library without the ABI symbols must throw";
        }
        catch (const ComponentError& error)
        {
            EXPECT_EQ(error.code(), ComponentErrorCode::kMissingSymbol);
            const std::string message = error.what();
            EXPECT_NE(message.find("astra_component_name"), std::string::npos) << message;
            EXPECT_NE(message.find(kMissingSymbolsPluginPath), std::string::npos) << message;
        }
        EXPECT_EQ(loader.mapped_count(), 0u);

        // The failed handle did not poison the loader: the next load works.
        ComponentLibrary::SharedPtr library = loader.load(kPluginPath);
        EXPECT_NE(library, nullptr);
    }

    TEST(ComponentLoader, MissingAbiSymbolRollsBackStaticRegistrations)
    {
        ComponentLoader loader;
        try
        {
            loader.load(kMissingAbiSymbolPluginPath);
            FAIL() << "loading a library without astra_component_abi_version must throw";
        }
        catch (const ComponentError& error)
        {
            EXPECT_EQ(error.code(), ComponentErrorCode::kMissingSymbol);
            const std::string message = error.what();
            EXPECT_NE(message.find("astra_component_abi_version"), std::string::npos) << message;
        }
        EXPECT_FALSE(loader.is_mapped(kMissingAbiSymbolPluginPath));

        // The static registration must be gone: Create reports kNotFound instead of
        // calling a factory that lives in the unloaded library.
        ASSERT_FALSE(ComponentRegistry::instance().contains(astra_components_test::kMissingAbiSymbolComponent));
        ExpectComponentError(
            [] { ComponentRegistry::instance().create(astra_components_test::kMissingAbiSymbolComponent, nullptr); },
            ComponentErrorCode::kNotFound);
    }

    TEST(ComponentLoader, AbiMismatchIsRefusedBeforeTheHook)
    {
        ComponentLoader loader;
        try
        {
            loader.load(kBadAbiPluginPath);
            FAIL() << "loading a plugin with a different ABI version must throw";
        }
        catch (const ComponentError& error)
        {
            EXPECT_EQ(error.code(), ComponentErrorCode::kAbiMismatch);
            const std::string message = error.what();
            EXPECT_NE(message.find("999"), std::string::npos) << message;
            EXPECT_NE(message.find(std::to_string(ComponentLoader::kAbiVersion)), std::string::npos) << message;
        }
        EXPECT_FALSE(loader.is_mapped(kBadAbiPluginPath));

        // The refused library registered nothing.
        EXPECT_FALSE(ComponentRegistry::instance().contains(astra_components_test::kTalkerComponent));
    }

    TEST(ComponentLoader, AnInstanceKeepsTheLibraryLoadedUntilItIsDestroyed)
    {
        ComponentLoader loader;
        ComponentLibrary::SharedPtr library = loader.load(kPluginPath);
        std::shared_ptr<astra::components::Component> component =
            ComponentRegistry::instance().create(astra_components_test::kTalkerComponent, nullptr);
        ASSERT_NE(component, nullptr);
        EXPECT_EQ(component->node(), nullptr);

        // Dropping the library handle is not enough: the instance holds it.
        library.reset();
        EXPECT_TRUE(loader.is_mapped(kPluginPath));
        EXPECT_TRUE(ComponentRegistry::instance().contains(astra_components_test::kTalkerComponent));

        // Destroying the instance runs the plugin destructor and only then unmaps the
        // library, which also removes the registrations.
        component.reset();
        EXPECT_FALSE(loader.is_mapped(kPluginPath));
        EXPECT_FALSE(ComponentRegistry::instance().contains(astra_components_test::kTalkerComponent));
        ExpectComponentError(
            [] { ComponentRegistry::instance().create(astra_components_test::kTalkerComponent, nullptr); },
            ComponentErrorCode::kNotFound);
    }

} // namespace