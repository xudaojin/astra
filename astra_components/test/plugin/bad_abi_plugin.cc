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
// A plugin with all three symbols whose ABI version does not match. The loader
// must refuse it before astra_component_register() runs, release the handle and
// leave no registration behind.

#include <cstdint>

#include "astra/components/component_loader.hpp"

extern "C" const char* astra_component_name(void) {
  return "astra_components_test_bad_abi_plugin";
}

extern "C" std::uint32_t astra_component_abi_version(void) { return 999; }

extern "C" void astra_component_register(void) {}

