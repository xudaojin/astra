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
#ifndef ASTRA_RMW_TESTING_BACKEND_CONTRACT_HPP_
#define ASTRA_RMW_TESTING_BACKEND_CONTRACT_HPP_

#include <functional>
#include <memory>

#include <gtest/gtest.h>

#include "astra/rmw/backend.hpp"
#include "astra/rmw/participant.hpp"

namespace astra
{
    namespace rmw
    {
        namespace testing
        {

            /// Factory of one fresh, not yet initialized backend instance.
            using BackendFactory = std::function<std::unique_ptr<astra::rmw::Backend>()>;

            /// The contract every astra_rmw backend must satisfy, as a gtest parameterized
            /// suite. One instantiation runs every case against one backend implementation:
            ///
            /// @code
            /// #include "astra_rmw/testing/backend_contract.hpp"
            ///
            /// using astra::rmw::testing::BackendContractTest;
            ///
            /// INSTANTIATE_TEST_SUITE_P(MyBackend, BackendContractTest,
            ///                          ::testing::Values(my_backend_factory));
            /// @endcode
            ///
            /// The fixture name must be unqualified at the instantiation site: gtest pastes
            /// the parameter into the name of the generated class.
            ///
            /// This is the whole integration cost of a new backend: implement
            /// astra::rmw::Backend and its entities, export the three plugin symbols
            /// (backend_registry.hpp) and instantiate this suite. **No file of astra_rmw
            /// changes**, which is what makes the plugin boundary real instead of nominal.
            ///
            /// Rules a case may rely on:
            ///  - one factory call per case, no state shared between cases;
            ///  - the fixture creates the backend but does not initialize it, so a case may
            ///    test the pre-Init path; the fixture calls Shutdown() and destroys the
            ///    backend during teardown;
            ///  - every timing assertion is a bounded deadline (seconds), never a fixed
            ///    sleep, so a real DDS backend with asynchronous discovery still passes.
            ///
            /// This header is a test artifact: it requires gtest, lives outside include/ and
            /// is never installed or exported (the \c astra_rmw_contract_testing target owns
            /// the include path). It is not part of the backend ABI.
            class BackendContractTest : public ::testing::TestWithParam<BackendFactory>
            {
            protected:
                void SetUp() override;
                void TearDown() override;

                /// The backend instance of this case; never null inside a case body.
                Backend& backend();

                /// Create and initialize the backend's participant.
                ///
                /// Reports the failure with ADD_FAILURE and returns nullptr (so the case can
                /// ASSERT_NE(nullptr, ...) and stop), which keeps the rest of the cases free
                /// of repeated error plumbing.
                std::unique_ptr<Participant> NewParticipant();

            private:
                std::unique_ptr<Backend> backend_;
            };

        } // namespace testing
    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_TESTING_BACKEND_CONTRACT_HPP_