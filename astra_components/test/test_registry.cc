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
// ComponentRegistry: registration, creation, node injection, the library
// ownership primitives the loader uses, and the thread-safety promise of
// docs/design/astra_components.md §3.3.

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "astra/components/component_registry.hpp"
#include "test/component_test_helpers.hpp"

namespace
{

    using astra::components::Component;
    using astra::components::ComponentError;
    using astra::components::ComponentErrorCode;
    using astra::components::ComponentFactory;
    using astra::components::ComponentRegistry;
    using astra::components::ScopedRegistrationOwner;
    using astra_components_test::ExpectComponentError;

    using Node = astra::rclcpp::Node;

    class Simple final : public Component
    {
    public:
        explicit Simple(Node::SharedPtr node) : Component(std::move(node)) {}

    protected:
        void on_configure() override {}
        void on_activate() override {}
        void on_deactivate() override {}
        void on_cleanup() override {}
        void on_shutdown() override {}
    };

    ComponentFactory MakeFactory(int* created = nullptr)
    {
        return [created](Node::SharedPtr node)
        {
            if (created != nullptr)
            {
                ++*created;
            }
            return std::make_shared<Simple>(std::move(node));
        };
    }

    TEST(ComponentRegistry, RegistersCreatesAndLists)
    {
        const std::string name = "test.registry.basic";
        ComponentRegistry& registry = ComponentRegistry::instance();
        registry.register_component(name, MakeFactory());

        EXPECT_TRUE(registry.contains(name));

        const std::vector<std::string> names = registry.names();
        EXPECT_NE(std::find(names.begin(), names.end(), name), names.end());
        EXPECT_TRUE(std::is_sorted(names.begin(), names.end()));

        std::shared_ptr<Component> component = registry.create(name, nullptr);
        ASSERT_NE(component, nullptr);
        EXPECT_EQ(component->state(), astra::components::LifecycleState::kUnconfigured);
        EXPECT_EQ(component->node(), nullptr);
        // The registry hands out a shared_ptr, so enable_shared_from_this works.
        EXPECT_NE(component->shared_from_this(), nullptr);
    }

    TEST(ComponentRegistry, DuplicateRegistrationIsRejectedAndKeepsTheFirstFactory)
    {
        const std::string name = "test.registry.duplicate";
        ComponentRegistry& registry = ComponentRegistry::instance();
        int first_created = 0;
        int second_created = 0;
        registry.register_component(name, MakeFactory(&first_created));

        ExpectComponentError([&registry, &name, &second_created]
                             { registry.register_component(name, MakeFactory(&second_created)); },
                             ComponentErrorCode::kAlreadyRegistered);

        ASSERT_NE(registry.create(name, nullptr), nullptr);
        EXPECT_EQ(first_created, 1);
        EXPECT_EQ(second_created, 0);
    }

    TEST(ComponentRegistry, UnknownNamesAndEmptyArgumentsAreRejected)
    {
        ComponentRegistry& registry = ComponentRegistry::instance();

        ExpectComponentError([&registry] { registry.create("test.registry.does_not_exist", nullptr); },
                             ComponentErrorCode::kNotFound);
        ExpectComponentError([&registry] { registry.register_component("", MakeFactory()); },
                             ComponentErrorCode::kInvalidArgument);
        ExpectComponentError([&registry] { registry.create("", nullptr); }, ComponentErrorCode::kInvalidArgument);
        ExpectComponentError([&registry] { registry.register_component("test.registry.null_factory", nullptr); },
                             ComponentErrorCode::kInvalidArgument);
    }

    TEST(ComponentRegistry, FactoryReturningNullIsRejected)
    {
        const std::string name = "test.registry.null_component";
        ComponentRegistry::instance().register_component(name, [](Node::SharedPtr) -> std::shared_ptr<Component>
                                                         { return nullptr; });
        ExpectComponentError([&name] { ComponentRegistry::instance().create(name, nullptr); },
                             ComponentErrorCode::kNullComponent);
    }

    TEST(ComponentRegistry, ConcurrentRegistrationsAndReadsAreSafe)
    {
        constexpr int kThreads = 4;
        constexpr int kPerThread = 25;
        std::atomic<int> failures{0};
        std::vector<std::thread> threads;
        threads.reserve(kThreads);
        for (int thread = 0; thread < kThreads; ++thread)
        {
            threads.emplace_back(
                [thread, &failures]
                {
                    ComponentRegistry& registry = ComponentRegistry::instance();
                    for (int index = 0; index < kPerThread; ++index)
                    {
                        const std::string name =
                            "test.registry.concurrent." + std::to_string(thread) + "." + std::to_string(index);
                        registry.register_component(name, MakeFactory());
                        // Reads must not corrupt or deadlock against the writers.
                        (void)registry.names();
                        if (!registry.contains(name))
                        {
                            failures.fetch_add(1);
                        }
                    }
                });
        }
        for (std::thread& thread : threads)
        {
            thread.join();
        }
        EXPECT_EQ(failures.load(), 0);

        ComponentRegistry& registry = ComponentRegistry::instance();
        for (int thread = 0; thread < kThreads; ++thread)
        {
            for (int index = 0; index < kPerThread; ++index)
            {
                EXPECT_TRUE(registry.contains("test.registry.concurrent." + std::to_string(thread) + "." +
                                              std::to_string(index)));
            }
        }
    }

    TEST(ComponentRegistry, ConcurrentDuplicateRegistrationHasExactlyOneWinner)
    {
        const std::string name = "test.registry.concurrent.duplicate";
        ComponentRegistry& registry = ComponentRegistry::instance();
        std::atomic<int> successes{0};
        std::atomic<int> duplicates{0};
        std::vector<std::thread> threads;
        for (int thread = 0; thread < 4; ++thread)
        {
            threads.emplace_back(
                [&registry, &name, &successes, &duplicates]
                {
                    try
                    {
                        registry.register_component(name, MakeFactory());
                        successes.fetch_add(1);
                    }
                    catch (const ComponentError& error)
                    {
                        if (error.code() == ComponentErrorCode::kAlreadyRegistered)
                        {
                            duplicates.fetch_add(1);
                        }
                    }
                });
        }
        for (std::thread& thread : threads)
        {
            thread.join();
        }
        EXPECT_EQ(successes.load(), 1);
        EXPECT_EQ(duplicates.load(), 3);
    }

    TEST(ComponentRegistry, LibraryScopeOwnsExactlyItsRegistrations)
    {
        const std::string library = "test.registry.library#1";
        ComponentRegistry& registry = ComponentRegistry::instance();
        {
            ScopedRegistrationOwner scope(library);
            registry.register_component("test.registry.library.a", MakeFactory());
            registry.register_component("test.registry.library.b", MakeFactory());
        }
        registry.register_component("test.registry.library.not_owned", MakeFactory());

        EXPECT_EQ(registry.library_component_count(library), 2);
        EXPECT_EQ(registry.unregister_library(library), 2);
        EXPECT_FALSE(registry.contains("test.registry.library.a"));
        EXPECT_FALSE(registry.contains("test.registry.library.b"));
        EXPECT_TRUE(registry.contains("test.registry.library.not_owned"));
    }

    TEST(ComponentRegistry, DuplicateDuringALibraryLoadIsRecordedNotThrown)
    {
        const std::string library = "test.registry.library#2";
        const std::string name = "test.registry.library.duplicate";
        ComponentRegistry& registry = ComponentRegistry::instance();
        {
            ScopedRegistrationOwner scope(library);
            registry.register_component(name, MakeFactory());
            // The static-registration path returns false instead of throwing: an
            // exception out of a .so initializer would terminate the process.
            EXPECT_FALSE(registry.try_register_component(name, MakeFactory()));
        }
        const std::vector<std::string> failures = registry.take_registration_failures(library);
        ASSERT_EQ(failures.size(), 1u);
        EXPECT_EQ(failures[0], name);
        EXPECT_TRUE(registry.take_registration_failures(library).empty());
        registry.unregister_library(library);
    }

} // namespace
