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
#ifndef ASTRA_COMPONENTS_EXCEPTIONS_HPP_
#define ASTRA_COMPONENTS_EXCEPTIONS_HPP_

/// The one exception type of the component layer
/// (`docs/design/astra_components.md` §3.6).

#include <stdexcept>
#include <string>

namespace astra::components
{

    /// Why a component operation failed. Grouped by the layer that decides it, so a
    /// caller can react without parsing the message.
    enum class ComponentErrorCode
    {
        /// An argument was empty or otherwise unusable.
        kInvalidArgument = 1,
        /// A lifecycle transition was requested from a state it is not defined for.
        kInvalidTransition,
        /// The operation needs a different lifecycle state than the current one, or
        /// the container has already been shut down.
        kInvalidState,
        /// register_component(): the name is already taken.
        kAlreadyRegistered,
        /// No component (or no loaded library) is registered under that name.
        kNotFound,
        /// The factory returned an empty shared_ptr.
        kNullComponent,
        /// load_component(): a component with that name is already loaded.
        kComponentAlreadyLoaded,
        /// The shared library could not be opened, or was not initialized.
        kLibraryLoadFailed,
        /// The library opened but does not export one of the three ABI symbols.
        kMissingSymbol,
        /// astra_component_abi_version() does not match ComponentLoader::kAbiVersion.
        kAbiMismatch,
        /// The plugin's registration hook failed or a registration was rejected.
        kRegistrationFailed,
        /// The library does not honour the plugin contract (an empty plugin name).
        kInvalidPlugin,
        /// A lifecycle callback threw; the state was left unchanged.
        kCallbackFailed,
    };

    /// Stable name of @p code, for diagnostics ("kAlreadyRegistered").
    const char* to_string(ComponentErrorCode code) noexcept;

    /// The error every component operation throws.
    ///
    /// The message always starts with "astra_components: " and names the operation,
    /// the object and the reason, so it can be shown without extra context. code()
    /// stays machine readable.
    class ComponentError : public std::runtime_error
    {
    public:
        ComponentError(ComponentErrorCode code, const std::string& what);

        ComponentErrorCode code() const noexcept { return code_; }

    private:
        ComponentErrorCode code_;
    };

} // namespace astra::components

#endif // ASTRA_COMPONENTS_EXCEPTIONS_HPP_
