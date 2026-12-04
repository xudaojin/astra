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
#include "minimal_backend.hpp"

// Deliberately exports create and destroy but not astra_rmw_backend_abi_version:
// an incomplete plugin must be rejected without leaking the loaded library.
extern "C" astra::rmw::Backend* astra_rmw_backend_create()
{
    return new astra::rmw::test_plugin::MinimalBackend("astra_rmw_missing_symbol_plugin");
}

extern "C" void astra_rmw_backend_destroy(astra::rmw::Backend* backend) { delete backend; }
