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
#ifndef ASTRA_RCL_TEST_RCL_TEST_SUPPORT_HPP_
#define ASTRA_RCL_TEST_RCL_TEST_SUPPORT_HPP_

// Shared constants of the astra_rcl test suite.

#include <string>

#include "astra/rcl/context.hpp"
#include "astra/rcl/errors.hpp"
#include "astra/rcl/types.hpp"
#include "astra/test/rcl/v1/gear_report.hpp"
#include "astra/test/rcl/v1/vehicle_state.hpp"

namespace astra_rcl_test
{

    using astra::test::rcl::v1::GearReport;
    using astra::test::rcl::v1::VehicleState;

    /// The backend plugins this build produced, injected by CMake.
    constexpr char kCycloneBackendPath[] = ASTRA_RCL_CYCLONEDDS_PLUGIN_PATH;
    /// The plugin behind ASTRA_RCL_DEFAULT_BACKEND_NAME. Cases that exercise the
    /// default backend must use this, not the Cyclone path: the loader matches the
    /// requested name against what the plugin registers (docs/03 D20).
    constexpr char kDefaultBackendPath[] = ASTRA_RCL_DEFAULT_PLUGIN_PATH;
    constexpr char kFakeBackendPath[] = ASTRA_RCL_FAKE_BACKEND_PLUGIN_PATH;
    /// The name the fake backend registers under (test/plugins/fake_backend.cc).
    constexpr char kFakeBackendName[] = "fake";

    inline constexpr char kVehicleStateTypeName[] = "astra::test::rcl::v1::VehicleState";
    inline constexpr char kVehicleStateSchemaHash[] = "0f1e2d3c4b5a69788796a5b4c3d2e1f0";
    /// A valid but different schema hash: the same type name on the same topic with a
    /// different wire identity, which is exactly what the type guard must reject.
    inline constexpr char kOtherSchemaHash[] = "f0e1d2c3b4a5968778695a4b3c2d1e0f";
    inline constexpr char kGearReportTypeName[] = "astra::test::rcl::v1::GearReport";

    /// The error state of the calling thread, for a readable assertion message.
    inline std::string LastError() { return std::string(astra_rcl_get_error_string()); }

    /// Init options that load @p path explicitly in @p domain.
    inline astra_rcl_init_options_t OptionsFor(const char* backend_name, const char* path, std::uint32_t domain)
    {
        astra_rcl_init_options_t options;
        options.backend_name = backend_name;
        options.backend_library_path = path;
        options.domain_id = domain;
        return options;
    }

} // namespace astra_rcl_test

#endif // ASTRA_RCL_TEST_RCL_TEST_SUPPORT_HPP_
