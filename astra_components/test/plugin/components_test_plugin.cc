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
// The good fixture plugin: three components, two registered statically, one
// registered from the ABI hook, plus the three exported C symbols.
//
// The classes live in an anonymous namespace on purpose: the test executable
// knows them only through Component, exactly like a third-party plugin.

#include "components_test_plugin.hpp"

#include <cstdint>
#include <memory>
#include <stdexcept>
#include <utility>

#include "astra/components/component.hpp"
#include "astra/components/component_loader.hpp"
#include "astra/components/component_registry.hpp"
#include "astra/rclcpp/rclcpp.hpp"
#include "astra_test_components_v1_Heartbeat.hpp"

namespace
{

    using astra::components::Component;
    using astra::rclcpp::Node;

    using Heartbeat = astra::test::components::v1::Heartbeat;

    /// The positive path: configures, publishes one sample on activate and drops
    /// the publisher again on deactivate.
    class Talker final : public Component
    {
    public:
        explicit Talker(Node::SharedPtr node) : Component(std::move(node)) {}

    protected:
        void on_configure() override
        {
            if (!node())
            {
                throw std::runtime_error("the container did not inject a node");
            }
            // The registry hands out a shared_ptr, so this must be usable.
            if (!shared_from_this())
            {
                throw std::runtime_error("the component is not owned by a shared_ptr");
            }
        }

        void on_activate() override
        {
            publisher_ =
                node()->create_publisher<Heartbeat>(astra_components_test::kHeartbeatTopic, astra::rclcpp::QoS(10));
            Heartbeat message;
            message.seq = astra_components_test::kHeartbeatSeq;
            message.source = astra_components_test::kHeartbeatSource;
            publisher_->publish(message);
        }

        void on_deactivate() override { publisher_.reset(); }

        void on_cleanup() override {}

        void on_shutdown() override { publisher_.reset(); }

    private:
        astra::rclcpp::Publisher<Heartbeat>::SharedPtr publisher_;
    };

    /// Configure always fails; used for the "failure does not pollute the state"
    /// and "one failing component does not break the others" cases.
    class Failing final : public Component
    {
    public:
        explicit Failing(Node::SharedPtr node) : Component(std::move(node)) {}

    protected:
        void on_configure() override { throw std::runtime_error("the failing fixture rejects configure()"); }
        void on_activate() override {}
        void on_deactivate() override {}
        void on_cleanup() override {}
        void on_shutdown() override {}
    };

    /// Registered from astra_component_register() once the program registered
    /// kMainOnlyComponent; the plain body keeps the focus on visibility.
    class SeesMain final : public Component
    {
    public:
        explicit SeesMain(Node::SharedPtr node) : Component(std::move(node)) {}

    protected:
        void on_configure() override {}
        void on_activate() override {}
        void on_deactivate() override {}
        void on_cleanup() override {}
        void on_shutdown() override {}
    };

} // namespace

ASTRA_REGISTER_COMPONENT(Talker, astra_components_test::kTalkerComponent)
ASTRA_REGISTER_COMPONENT(Failing, astra_components_test::kFailingComponent)

extern "C" const char* astra_component_name(void) { return astra_components_test::kPluginLibraryName; }

extern "C" std::uint32_t astra_component_abi_version(void) { return astra::components::ComponentLoader::kAbiVersion; }

extern "C" void astra_component_register(void)
{
    // This hook is authoritative on *every* load. ASTRA_REGISTER_COMPONENT runs
    // the registrars once per process (dlclose() keeps a library that defines GNU
    // unique symbols mapped, so the initializers do not run again), while the
    // loader removes this library's entries before unloading it. A plugin that
    // wants to be loadable again therefore has to ensure the registration here;
    // the contains() guard keeps the static path and the hook from colliding.
    astra::components::ComponentRegistry& registry = astra::components::ComponentRegistry::instance();
    if (!registry.contains(astra_components_test::kTalkerComponent))
    {
        registry.register_component(astra_components_test::kTalkerComponent,
                                    [](Node::SharedPtr node) -> std::shared_ptr<Component>
                                    { return std::make_shared<Talker>(std::move(node)); });
    }
    if (!registry.contains(astra_components_test::kFailingComponent))
    {
        registry.register_component(astra_components_test::kFailingComponent,
                                    [](Node::SharedPtr node) -> std::shared_ptr<Component>
                                    { return std::make_shared<Failing>(std::move(node)); });
    }

    // The D12 proof: this runs inside the loader's call, i.e. in the same process
    // as the registry the test executable writes to.
    if (registry.contains(astra_components_test::kMainOnlyComponent) &&
        !registry.contains(astra_components_test::kSeesMainComponent))
    {
        registry.register_component(astra_components_test::kSeesMainComponent,
                                    [](Node::SharedPtr node) -> std::shared_ptr<Component>
                                    { return std::make_shared<SeesMain>(std::move(node)); });
    }
}
