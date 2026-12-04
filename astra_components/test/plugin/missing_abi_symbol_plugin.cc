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
// Registers a component from a static initializer, then lacks
// astra_component_abi_version(). The loader must roll the registration back
// before dlclosing: otherwise the registry keeps a factory whose code has just
// been unmapped, and Create would jump into freed text.

#include <cstdint>
#include <memory>
#include <utility>

#include "astra/components/component.hpp"
#include "astra/components/component_registry.hpp"
#include "components_test_plugin.hpp"

namespace
{

    using astra::components::Component;
    using astra::rclcpp::Node;

    class RegisteredBeforeTheFailure final : public Component
    {
    public:
        explicit RegisteredBeforeTheFailure(Node::SharedPtr node) : Component(std::move(node)) {}

    protected:
        void on_configure() override {}
        void on_activate() override {}
        void on_deactivate() override {}
        void on_cleanup() override {}
        void on_shutdown() override {}
    };

} // namespace

ASTRA_REGISTER_COMPONENT(RegisteredBeforeTheFailure, astra_components_test::kMissingAbiSymbolComponent)

extern "C" const char* astra_component_name(void) { return "astra_components_test_missing_abi_symbol_plugin"; }

extern "C" void astra_component_register(void) {}
