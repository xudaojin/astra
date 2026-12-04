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
#ifndef ASTRA_COMPONENTS_TEST_PLUGIN_COMPONENTS_TEST_PLUGIN_HPP_
#define ASTRA_COMPONENTS_TEST_PLUGIN_COMPONENTS_TEST_PLUGIN_HPP_

// Names shared by the fixture plugin and the tests. Including this header does
// not link the plugin: the tests load the .so at run time and compare strings.

#include <cstdint>

namespace astra_components_test
{

    /// astra_component_name() of the good fixture plugin.
    constexpr char kPluginLibraryName[] = "astra_components_test_plugin";

    /// Registered with ASTRA_REGISTER_COMPONENT and publishes on activate.
    constexpr char kTalkerComponent[] = "test.components.talker";

    /// Registered with ASTRA_REGISTER_COMPONENT; on_configure() always throws.
    constexpr char kFailingComponent[] = "test.components.failing";

    /// Registered from astra_component_register(), but only when the program
    /// registered kMainOnlyComponent first (the D12 visibility proof).
    constexpr char kSeesMainComponent[] = "test.plugin_sees_main";

    /// Registered by the static_registration_plugin.cc fixture only.
    constexpr char kStaticOnlyComponent[] = "test.components.static_only";

    /// Registered statically by a library that lacks astra_component_abi_version();
    /// the loader must roll this registration back before unloading.
    constexpr char kMissingAbiSymbolComponent[] = "test.components.missing_abi_symbol";

    /// Registered by the test executable, never by the plugin.
    constexpr char kMainOnlyComponent[] = "test.main_only";

    /// The topic the talker publishes on, in the container's node.
    constexpr char kHeartbeatTopic[] = "/astra_components_test/heartbeat";

    constexpr char kHeartbeatSource[] = "plugin_talker";

    constexpr std::int64_t kHeartbeatSeq = 7;

} // namespace astra_components_test

#endif // ASTRA_COMPONENTS_TEST_PLUGIN_COMPONENTS_TEST_PLUGIN_HPP_