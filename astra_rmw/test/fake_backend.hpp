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
#ifndef ASTRA_RMW_TEST_FAKE_BACKEND_HPP_
#define ASTRA_RMW_TEST_FAKE_BACKEND_HPP_

#include <memory>

#include "astra/rmw/backend.hpp"

namespace astra
{
    namespace rmw
    {
        namespace fake
        {

            /// Create the in-process reference backend these tests run the contract against.
            ///
            /// Test only, and deliberately not a transport: no DDS, no threads, no
            /// serialization. One instance owns a process-local map from topic to the readers
            /// created from that same instance, which is exactly enough to prove that
            /// contract suite cases (a)–(i) are satisfiable and to keep the suite itself
            /// under regression. Diagnostics go through BackendOptions::log_sink only; this
            /// file contains no printf/fwrite/cerr.
            std::unique_ptr<Backend> MakeFakeBackend();

        } // namespace fake
    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_TEST_FAKE_BACKEND_HPP_
