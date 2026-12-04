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
// A plugin registered *only* by ASTRA_REGISTER_COMPONENT: its ABI hook is a
// no-op. This is the fixture that proves the macro performs a real static
// registration (the main fixture also re-registers from its hook, so it cannot
// isolate the macro).
//
// Consequence of the one-shot static initialization: this library is loadable
// once per process. That is the documented boundary of static-only plugins
// (docs/design/astra_components.md §5.4).

#include <cstdint>
#include <memory>
#include <utility>

#include "astra/components/component.hpp"
#include "astra/components/component_loader.hpp"
#include "astra/components/component_registry.hpp"

namespace
{

    using astra::components::Component;
    using astra::rclcpp::Node;

    class StaticOnly final : public Component
    {
    public:
        explicit StaticOnly(Node::SharedPtr node) : Component(std::move(node)) {}

    protected:
        void on_configure() override {}
        void on_activate() override {}
        void on_deactivate() override {}
        void on_cleanup() override {}
        void on_shutdown() override {}
    };

} // namespace

ASTRA_REGISTER_COMPONENT(StaticOnly, "test.components.static_only")

extern "C" const char* astra_component_name(void) { return "astra_components_test_static_registration_plugin"; }

extern "C" std::uint32_t astra_component_abi_version(void) { return astra::components::ComponentLoader::kAbiVersion; }

extern "C" void astra_component_register(void) {}
