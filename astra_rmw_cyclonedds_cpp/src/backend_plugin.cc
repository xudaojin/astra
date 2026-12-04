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
// Plugin entry points of the Cyclone DDS backend (astra/rmw/backend_registry.hpp).
//
// This is the only translation unit that exports C symbols: the module is built
// with a hidden default visibility (see CMakeLists.txt), so a consumer of the .so
// sees exactly the three functions the plugin ABI describes.
//
// The body is a thin adapter on purpose: the backend object itself lives in the
// static core of this module, and no header of the core leaks out of the .so.

#include <cstdint>
#include <memory>

#include "astra/rmw/backend.hpp"
#include "astra/rmw/backend_registry.hpp"
#include "astra/rmw/types.hpp"
#include "astra/rmw_cyclonedds/detail/backend.hpp"

#if defined(__GNUC__) || defined(__clang__)
#define ASTRA_RMW_CYCLONEDDS_EXPORT __attribute__((visibility("default")))
#else
#define ASTRA_RMW_CYCLONEDDS_EXPORT
#endif

extern "C" ASTRA_RMW_CYCLONEDDS_EXPORT astra::rmw::Backend* astra_rmw_backend_create(void)
{
    return new astra::rmw::cyclonedds::CycloneBackend();
}

extern "C" ASTRA_RMW_CYCLONEDDS_EXPORT void astra_rmw_backend_destroy(astra::rmw::Backend* backend) { delete backend; }

extern "C" ASTRA_RMW_CYCLONEDDS_EXPORT std::uint32_t astra_rmw_backend_abi_version(void)
{
    // kBackendAbiVersion is owned by astra_rmw: never copy the value here, or the
    // plugin would claim an ABI it was not compiled against.
    return astra::rmw::kBackendAbiVersion;
}

#undef ASTRA_RMW_CYCLONEDDS_EXPORT
