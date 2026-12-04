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

#include "astra_rmw/testing/backend_contract.hpp"
#include "test/fake_backend.hpp"

// gtest pastes the fixture name into a class name, so it must be unqualified
// here (the header documents this in its usage example).
using astra::rmw::testing::BackendContractTest;
using astra::rmw::testing::BackendFactory;

namespace
{

    BackendFactory MakeFakeBackendFactory() { return BackendFactory(&astra::rmw::fake::MakeFakeBackend); }

} // namespace

// The whole integration cost of a backend: one instantiation line. Nothing in
// astra_rmw changes when a new backend arrives (docs/design/astra_rmw.md §6).
// A real backend replaces the factory below with its own plugin entry point.
INSTANTIATE_TEST_SUITE_P(FakeBackend, BackendContractTest, ::testing::Values(MakeFakeBackendFactory()));
