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
// ComponentContainer: the end-to-end path of a dynamically loaded component
// (load -> create -> configure -> activate -> publish -> deactivate -> cleanup
// -> unload), the failure paths, the destruction order and the D12 proof that
// the registry is one process-wide singleton.

#include <gtest/gtest.h>

#include <chrono>
#include <memory>
#include <string>
#include <utility>

#include "astra/components/component.hpp"
#include "astra/components/component_container.hpp"
#include "astra/components/component_registry.hpp"
#include "astra/rclcpp/rclcpp.hpp"
#include "astra_test_components_v1_Heartbeat.hpp"
#include "test/component_test_helpers.hpp"
#include "test/components_test_support.hpp"
#include "test/plugin/components_test_plugin.hpp"

namespace
{

    using astra::components::Component;
    using astra::components::ComponentContainer;
    using astra::components::ComponentErrorCode;
    using astra::components::ComponentRegistry;
    using astra::components::LifecycleState;
    using astra::test::components::v1::Heartbeat;
    using astra_components_test::ExpectComponentError;
    using astra_components_test::SpinUntil;

    constexpr char kPluginPath[] = ASTRA_COMPONENTS_TEST_PLUGIN_PATH;

    /// The component the test executable itself registers (never the plugin). The
    /// D12 case registers it before loading the plugin.
    class MainProbe final : public Component
    {
    public:
        explicit MainProbe(astra::rclcpp::Node::SharedPtr node) : Component(std::move(node)) {}

    protected:
        void on_configure() override {}
        void on_activate() override {}
        void on_deactivate() override {}
        void on_cleanup() override {}
        void on_shutdown() override {}
    };

    class ComponentContainerTest : public ::testing::Test
    {
    protected:
        static void SetUpTestSuite() { context_ = astra_components_test::MakeContext(); }
        static void TearDownTestSuite() { context_.reset(); }

        static astra::rclcpp::Context::SharedPtr context_;
    };

    astra::rclcpp::Context::SharedPtr ComponentContainerTest::context_;

    TEST_F(ComponentContainerTest, LoadConfigureActivatePublishDeactivateCleanupUnload)
    {
        ComponentContainer container(context_);
        int received = 0;
        Heartbeat last;
        auto subscription = container.node()->create_subscription<Heartbeat>(
            astra_components_test::kHeartbeatTopic, astra::rclcpp::QoS(10),
            [&received, &last](std::shared_ptr<const Heartbeat> message)
            {
                last = *message;
                ++received;
            },
            astra_components_test::IntraProcessSubscription());
        (void)subscription;

        std::shared_ptr<Component> component =
            container.load_component(kPluginPath, astra_components_test::kTalkerComponent);
        ASSERT_NE(component, nullptr);
        EXPECT_EQ(component->node(), container.node());
        EXPECT_EQ(component->state(), LifecycleState::kUnconfigured);

        component->configure();
        EXPECT_EQ(component->state(), LifecycleState::kInactive);
        component->activate();
        EXPECT_EQ(component->state(), LifecycleState::kActive);

        ASSERT_TRUE(SpinUntil(container, [&received] { return received > 0; }));
        EXPECT_EQ(received, 1);
        EXPECT_EQ(last.source, astra_components_test::kHeartbeatSource);
        EXPECT_EQ(last.seq, astra_components_test::kHeartbeatSeq);

        component->deactivate();
        EXPECT_EQ(component->state(), LifecycleState::kInactive);
        component->cleanup();
        EXPECT_EQ(component->state(), LifecycleState::kUnconfigured);

        // The local handle is the caller's share of the instance; a loaded plugin
        // stays mapped while any instance of it is alive (docs §4.4). Release it
        // before asking the container to unload, then the library goes too.
        component.reset();
        container.unload_component(astra_components_test::kTalkerComponent);
        EXPECT_FALSE(container.is_component_loaded(astra_components_test::kTalkerComponent));
        EXPECT_EQ(container.component_count(), 0u);
        // The .so itself stays mapped until the container dies (the node holds weak
        // references to entities whose code lives in it, docs §4.6), but the
        // registration is gone: Create reports an error instead of jumping into an
        // unmapped factory.
        EXPECT_TRUE(container.loader().is_mapped(kPluginPath));
        EXPECT_FALSE(ComponentRegistry::instance().contains(astra_components_test::kTalkerComponent));
        ExpectComponentError(
            [&container]
            { ComponentRegistry::instance().create(astra_components_test::kTalkerComponent, container.node()); },
            ComponentErrorCode::kNotFound);
    }

    TEST_F(ComponentContainerTest, OneLibraryServesSeveralComponents)
    {
        ComponentContainer container(context_);
        std::shared_ptr<Component> talker =
            container.load_component(kPluginPath, astra_components_test::kTalkerComponent);
        std::shared_ptr<Component> failing =
            container.load_component(kPluginPath, astra_components_test::kFailingComponent);
        ASSERT_NE(talker, nullptr);
        ASSERT_NE(failing, nullptr);
        // The container is the only owner from here on, so the library's lifetime is
        // decided by what the container still holds.
        talker.reset();
        failing.reset();
        EXPECT_TRUE(container.loader().is_mapped(kPluginPath));
        EXPECT_EQ(container.component_count(), 2u);

        container.unload_component(astra_components_test::kTalkerComponent);
        // The second component still holds the library and keeps its own registration,
        // while the unloaded name is no longer creatable.
        EXPECT_TRUE(container.loader().is_mapped(kPluginPath));
        EXPECT_TRUE(ComponentRegistry::instance().contains(astra_components_test::kFailingComponent));
        EXPECT_FALSE(ComponentRegistry::instance().contains(astra_components_test::kTalkerComponent));

        container.unload_component(astra_components_test::kFailingComponent);
        // Last component: the library is retired (registrations gone, code kept until
        // the container destroys its node).
        EXPECT_TRUE(container.loader().is_mapped(kPluginPath));
        EXPECT_FALSE(ComponentRegistry::instance().contains(astra_components_test::kFailingComponent));
    }

    TEST_F(ComponentContainerTest, DuplicateComponentNameIsRejected)
    {
        ComponentContainer container(context_);
        ASSERT_NE(container.load_component(kPluginPath, astra_components_test::kTalkerComponent), nullptr);
        ExpectComponentError([&container]
                             { container.load_component(kPluginPath, astra_components_test::kTalkerComponent); },
                             ComponentErrorCode::kComponentAlreadyLoaded);
        EXPECT_EQ(container.component_count(), 1u);
        container.unload_component(astra_components_test::kTalkerComponent);
    }

    TEST_F(ComponentContainerTest, UnknownComponentReleasesTheFreshlyLoadedLibrary)
    {
        ComponentContainer container(context_);
        ExpectComponentError([&container] { container.load_component(kPluginPath, "test.components.does_not_exist"); },
                             ComponentErrorCode::kNotFound);
        EXPECT_EQ(container.component_count(), 0u);
        EXPECT_FALSE(container.loader().is_mapped(kPluginPath));
        EXPECT_FALSE(ComponentRegistry::instance().contains(astra_components_test::kTalkerComponent));
    }

    TEST_F(ComponentContainerTest, AConfigureFailureDoesNotBreakTheOtherComponents)
    {
        ComponentContainer container(context_);
        std::shared_ptr<Component> talker =
            container.load_component(kPluginPath, astra_components_test::kTalkerComponent);
        ASSERT_EQ(container.activate_all(), 1u);
        ASSERT_EQ(talker->state(), LifecycleState::kActive);

        std::shared_ptr<Component> failing =
            container.load_component(kPluginPath, astra_components_test::kFailingComponent);
        ExpectComponentError([&container] { container.activate_all(); }, ComponentErrorCode::kCallbackFailed);
        EXPECT_EQ(failing->state(), LifecycleState::kUnconfigured);
        EXPECT_EQ(talker->state(), LifecycleState::kActive);

        container.unload_component(astra_components_test::kFailingComponent);
        container.unload_component(astra_components_test::kTalkerComponent);
        talker.reset();
        failing.reset();
        // Retired, not yet dlclose()d: that happens with the container's node (§4.6).
        EXPECT_TRUE(container.loader().is_mapped(kPluginPath));
    }

    TEST_F(ComponentContainerTest, DestructionDestroysInstancesBeforeUnloadingTheLibrary)
    {
        std::weak_ptr<Component> weak;
        {
            ComponentContainer container(context_);
            std::shared_ptr<Component> component =
                container.load_component(kPluginPath, astra_components_test::kTalkerComponent);
            ASSERT_EQ(container.activate_all(), 1u);
            weak = component;
            EXPECT_FALSE(weak.expired());
        }
        // The destructor finalized and destroyed the instance, then unloaded the .so:
        // the weak pointer is expired and no registration outlived the library.
        EXPECT_TRUE(weak.expired());
        EXPECT_FALSE(ComponentRegistry::instance().contains(astra_components_test::kTalkerComponent));
        EXPECT_FALSE(astra::components::ComponentLoader().is_mapped(kPluginPath));
    }

    TEST_F(ComponentContainerTest, LoadAfterShutdownIsRejectedAndShutdownIsIdempotent)
    {
        ComponentContainer container(context_);
        container.shutdown();
        container.shutdown();
        ExpectComponentError([&container]
                             { container.load_component(kPluginPath, astra_components_test::kTalkerComponent); },
                             ComponentErrorCode::kInvalidState);
        EXPECT_EQ(container.spin_once(std::chrono::milliseconds(1)), 0u);
    }

    TEST_F(ComponentContainerTest, ActivateAllRejectsAFinalizedComponent)
    {
        ComponentContainer container(context_);
        std::shared_ptr<Component> component =
            container.load_component(kPluginPath, astra_components_test::kTalkerComponent);
        component->shutdown();
        ASSERT_EQ(component->state(), LifecycleState::kFinalized);
        ExpectComponentError([&container] { container.activate_all(); }, ComponentErrorCode::kInvalidState);
        container.unload_component(astra_components_test::kTalkerComponent);
        EXPECT_FALSE(ComponentRegistry::instance().contains(astra_components_test::kTalkerComponent));
    }

    TEST(ComponentContainerConstructor, NullContextIsRejected)
    {
        ExpectComponentError(
            []
            {
                const astra::rclcpp::Context::SharedPtr null_context;
                ComponentContainer container{null_context};
                (void)container;
            },
            ComponentErrorCode::kInvalidArgument);
    }

    TEST_F(ComponentContainerTest, UnloadingAnUnknownComponentIsAnError)
    {
        ComponentContainer container(context_);
        ExpectComponentError([&container] { container.unload_component("test.components.missing"); },
                             ComponentErrorCode::kNotFound);
    }

    TEST_F(ComponentContainerTest, AnInstanceOutlivesItsContainerAndKeepsTheLibraryMapped)
    {
        std::shared_ptr<Component> component;
        {
            ComponentContainer container(context_);
            component = container.load_component(kPluginPath, astra_components_test::kTalkerComponent);
            ASSERT_NE(component, nullptr);
            ASSERT_EQ(container.activate_all(), 1u);
            container.unload_component(astra_components_test::kTalkerComponent);
            // The container's node dies with it, but this instance still owns the .so.
        }
        ASSERT_NE(component, nullptr);
        EXPECT_EQ(component->state(), LifecycleState::kFinalized);
        EXPECT_TRUE(astra::components::ComponentLoader().is_mapped(kPluginPath));

        // Destroying the last instance destroys the plugin object first and releases
        // the library second; only now may the code be unmapped (docs §4.4).
        component.reset();
        EXPECT_FALSE(astra::components::ComponentLoader().is_mapped(kPluginPath));
    }

    TEST_F(ComponentContainerTest, ProgramRegistrationIsVisibleInsideThePlugin)
    {
        // D12: the plugin's registration hook sees a component registered by this
        // executable. If the registry were a per-library copy, contains() would be
        // false, the hook would register nothing, and the load below would throw
        // kNotFound instead of returning a component.
        ASSERT_FALSE(astra::components::ComponentLoader().is_mapped(kPluginPath));
        ComponentRegistry::instance().register_component(
            astra_components_test::kMainOnlyComponent,
            [](astra::rclcpp::Node::SharedPtr node) -> std::shared_ptr<Component>
            { return std::make_shared<MainProbe>(std::move(node)); });
        EXPECT_TRUE(ComponentRegistry::instance().contains(astra_components_test::kMainOnlyComponent));

        ComponentContainer container(context_);
        std::shared_ptr<Component> component =
            container.load_component(kPluginPath, astra_components_test::kSeesMainComponent);
        ASSERT_NE(component, nullptr);
        EXPECT_TRUE(ComponentRegistry::instance().contains(astra_components_test::kSeesMainComponent));
        component->configure();
        component->activate();
        EXPECT_EQ(component->state(), LifecycleState::kActive);

        component.reset();
        container.unload_component(astra_components_test::kSeesMainComponent);
        EXPECT_FALSE(ComponentRegistry::instance().contains(astra_components_test::kSeesMainComponent));
    }

} // namespace