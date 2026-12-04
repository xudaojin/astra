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
#ifndef ASTRA_RMW_BACKEND_HPP_
#define ASTRA_RMW_BACKEND_HPP_

#include <cstdint>
#include <memory>
#include <string>

#include "astra/rmw/log_sink.hpp"
#include "astra/rmw/participant.hpp"
#include "astra/rmw/types.hpp"

namespace astra
{
    namespace rmw
    {

        /// One loaded communication implementation.
        ///
        /// A backend is a process-wide singleton of its plugin: one instance owns the
        /// vendor runtime, and every participant of the process is created from it. The
        /// three lifecycle methods are idempotent:
        ///  - Init() on an initialized backend is Ok and changes nothing;
        ///  - Shutdown() on a shut-down backend is Ok;
        ///  - Init() after Shutdown() is a fresh initialization.
        ///
        /// Threading: Init/Shutdown/IsInitialized/CreateParticipant may be called
        /// concurrently; Name() must be callable at any time, including before Init().
        class Backend
        {
        public:
            virtual ~Backend();

            /// Stable plugin name, for example "cyclonedds"; used as the registry key of
            /// BackendRegistry::LoadLibrary(). Must be non-null and non-empty.
            virtual const char* Name() const = 0;

            /// Bring the vendor runtime up and install @p options.
            ///
            /// Errors: kInvalidArgument (unusable domain), kAlreadyExists (a conflicting
            /// vendor entity is already up), kUnsupported (a requested feature is missing
            /// in this build), kBackendFailure (vendor error).
            virtual Result Init(const struct BackendOptions& options) = 0;

            /// Tear the vendor runtime down. Every participant created by this backend
            /// becomes unusable (its methods return kNotInitialized) but stays safe to
            /// destroy. Errors: kBackendFailure.
            virtual Result Shutdown() = 0;

            /// Create a participant in BackendOptions::domain.
            ///
            /// @param[out] out receives the participant, or nullptr on failure.
            /// Errors: kInvalidArgument (null @p out), kNotInitialized (Init() was never
            /// called or Shutdown() ran), kBackendFailure.
            virtual Result CreateParticipant(std::unique_ptr<Participant>* out) = 0;

            /// True between a successful Init() and the next Shutdown().
            virtual bool IsInitialized() const = 0;
        };

        /// Initialization parameters, frozen with the plugin ABI.
        struct BackendOptions
        {
            /// Domain id, passed through to the vendor. Defaults to "0", which is the
            /// portable domain identifier in both DDS vendors.
            std::string domain{"0"};
            /// The only diagnostic channel of a backend; see log_sink.hpp.
            LogSink log_sink{};
        };

    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_BACKEND_HPP_
