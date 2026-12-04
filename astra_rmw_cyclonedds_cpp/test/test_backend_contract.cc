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
#include <gtest/gtest.h>

#include <memory>

#include "astra/rmw/backend.hpp"
#include "astra/rmw/backend_registry.hpp"
#include "astra/rmw/types.hpp"
#include "astra_rmw/testing/backend_contract.hpp"

// gtest pastes the fixture name into a class name, so it must be unqualified here
// (testing/backend_contract.hpp documents this in its usage example).
using astra::rmw::testing::BackendContractTest;
using astra::rmw::testing::BackendFactory;

namespace
{

    // One fresh, not yet initialized backend per case, built through the plugin entry
    // point of the .so this test links: the contract suite never includes a header of
    // this module, so the plugin boundary is exercised, not simulated.
    BackendFactory MakeCycloneBackendFactory()
    {
        return BackendFactory([]()
                              { return std::unique_ptr<astra::rmw::Backend>(astra::rmw::astra_rmw_backend_create()); });
    }

} // namespace

// The 11 contract cases of astra_rmw against the Cyclone DDS backend. Nothing in
// astra_rmw changes for this (docs/design/astra_rmw.md §6.1); if a case cannot be
// satisfied the backend is wrong, not the suite.
INSTANTIATE_TEST_SUITE_P(Cyclone, BackendContractTest, ::testing::Values(MakeCycloneBackendFactory()));
