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
#ifndef ASTRA_COMPONENTS_COMPONENTS_HPP_
#define ASTRA_COMPONENTS_COMPONENTS_HPP_

/// The umbrella header of the component layer
/// (`docs/design/astra_components.md` §3.1).
///
/// Usage:
/// #include <astra/components/components.hpp>
///
/// class Talker final : public astra::components::Component { ... };
/// ASTRA_REGISTER_COMPONENT(Talker, "demo.talker")
///
/// astra::components::ComponentContainer container(context);
/// container.load_component("libdemo_plugin.so", "demo.talker");
/// container.activate_all();
/// container.spin_once(std::chrono::milliseconds(50));

#include "astra/components/component.hpp"
#include "astra/components/component_container.hpp"
#include "astra/components/component_loader.hpp"
#include "astra/components/component_registry.hpp"
#include "astra/components/exceptions.hpp"

namespace astra
{

    // A thin facade, not a second implementation: every name below is the
    // astra::components type, so both spellings are interchangeable.
    using components::Component;
    using components::ComponentContainer;
    using components::ComponentError;
    using components::ComponentErrorCode;
    using components::ComponentLibrary;
    using components::ComponentLoader;
    using components::ComponentRegistry;
    using components::LifecycleState;
    using components::ScopedRegistrationOwner;
    using components::to_string;

} // namespace astra

#endif // ASTRA_COMPONENTS_COMPONENTS_HPP_
