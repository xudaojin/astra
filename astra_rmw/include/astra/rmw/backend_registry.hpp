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
#ifndef ASTRA_RMW_BACKEND_REGISTRY_HPP_
#define ASTRA_RMW_BACKEND_REGISTRY_HPP_

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "astra/rmw/backend.hpp"
#include "astra/rmw/types.hpp"

namespace astra
{
    namespace rmw
    {

        /// Signature of the three symbols every backend library must export.
        ///
        /// The header half of the plugin ABI; the other half is every struct and every
        /// interface class of this module. A backend is one translation unit that
        /// defines:
        ///
        /// @code
        /// extern "C" astra::rmw::Backend* astra_rmw_backend_create() {
        ///   return new MyBackend();
        /// }
        /// extern "C" void astra_rmw_backend_destroy(astra::rmw::Backend* backend) {
        ///   delete backend;
        /// }
        /// extern "C" std::uint32_t astra_rmw_backend_abi_version() {
        ///   return astra::rmw::kBackendAbiVersion;
        /// }
        /// @endcode
        ///
        /// and links only astra_rmw plus its vendor SDK.
        extern "C" {

        /// Allocate the process-wide backend instance. The caller owns it and must hand
        /// it back to astra_rmw_backend_destroy(). May return null on failure.
        astra::rmw::Backend* astra_rmw_backend_create(void);

        /// Destroy an instance returned by astra_rmw_backend_create().
        void astra_rmw_backend_destroy(astra::rmw::Backend* backend);

        /// The kBackendAbiVersion the library was compiled against.
        std::uint32_t astra_rmw_backend_abi_version(void);

        } // extern "C"

        /// Resolved astra_rmw_backend_create().
        using BackendCreateFunction = Backend* (*)();
        /// Resolved astra_rmw_backend_destroy().
        using BackendDestroyFunction = void (*)(Backend*);
        /// Resolved astra_rmw_backend_abi_version().
        using BackendAbiVersionFunction = std::uint32_t (*)();

        /// The process-wide plugin registry.
        ///
        /// Two ways in: Register() for a backend linked into the process (tests, static
        /// builds) and LoadLibrary() for a plugin .so. Both key the entry by
        /// Backend::Name(), so the second registration of a name fails with
        /// kAlreadyExists.
        ///
        /// Threading: every method is synchronized internally. Find() returns a raw
        /// pointer that stays valid until the next Register(), LoadLibrary() or
        /// UnloadAll() on any thread; do not cache it across those calls.
        class BackendRegistry
        {
        public:
            /// The one registry of this process (one per loaded copy of astra_rmw; a
            /// plugin must not carry its own copy of the library).
            static BackendRegistry& Instance();

            /// Take ownership of an already constructed backend under @p name.
            ///
            /// Errors: kInvalidArgument (empty @p name or null @p backend),
            /// kAlreadyExists. On failure the backend is destroyed by the caller's
            /// unique_ptr, so nothing leaks.
            Result Register(std::string name, std::unique_ptr<Backend> backend);

            /// dlopen @p path, verify the plugin ABI, create the backend and register it.
            ///
            /// The load is all-or-nothing: a missing symbol, a wrong ABI version or a
            /// duplicate name closes the handle and destroys the instance before the
            /// Result comes back, so a failed call never leaks a mapping.
            ///
            /// Errors: kInvalidArgument (empty @p path), kNotFound (dlopen failed; the
            /// message carries the path and the loader text), kBackendFailure (a symbol is
            /// missing, the create function returned null or threw), kProtocolVersionMismatch
            /// (astra_rmw_backend_abi_version() != kBackendAbiVersion; the message names
            /// both versions), kAlreadyExists (that backend name is already registered).
            Result LoadLibrary(const std::string& path);

            /// The registered backend named @p name, or nullptr.
            Backend* Find(std::string_view name);

            /// Every registered name, sorted.
            std::vector<std::string> Names() const;

            /// Destroy every backend (calling Shutdown() on the initialized ones), then
            /// close every plugin library. The order is load bearing: a backend object
            /// lives in the .so that created it, so the object must be destroyed while its
            /// code is still mapped.
            ///
            /// Never fails as a whole: the first library that could not be closed is
            /// reported (the rest are still closed), and an empty registry is Ok. Safe to
            /// call repeatedly; it also runs from the registry destructor.
            Result UnloadAll();

            BackendRegistry(const BackendRegistry&) = delete;
            BackendRegistry& operator=(const BackendRegistry&) = delete;

        private:
            BackendRegistry();
            ~BackendRegistry();

            struct Impl;
            std::unique_ptr<Impl> impl_;
        };

    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_BACKEND_REGISTRY_HPP_
