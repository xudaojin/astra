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
#ifndef ASTRA_COMPONENTS_COMPONENT_LOADER_HPP_
#define ASTRA_COMPONENTS_COMPONENT_LOADER_HPP_

/// Dynamic loading of component plugins and the three-symbol plugin ABI
/// (`docs/design/astra_components.md` §3.4).

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

#include "astra/components/exceptions.hpp"
#include "astra/rcutils/shared_library.hpp"

/// The ABI every component plugin exports (C linkage, frozen at version 1).
///
/// A plugin is a shared library that defines exactly these three functions; the
/// header only declares them, the plugin defines them:
///
///  - astra_component_name()       the plugin's own identity, for diagnostics;
///  - astra_component_abi_version() ComponentLoader::kAbiVersion the plugin was
///    built against. A mismatch is refused before the library's registration
///    hook runs;
///  - astra_component_register()   the registration hook. Registrations made by
///    ASTRA_REGISTER_COMPONENT already ran inside dlopen(); this hook is called
///    after the ABI check and is where a plugin whose registration objects were
///    dropped (an unreferenced static archive) can register explicitly.
///
/// The signatures are part of the ABI: changing either side breaks the loader's
/// reinterpret_cast, which the version check is there to catch.
extern "C" {

const char* astra_component_name(void);

void astra_component_register(void);

std::uint32_t astra_component_abi_version(void);

} // extern "C"

namespace astra::components
{

    /// One loaded plugin library, and the owner of the dlopen() handle.
    ///
    /// The object is reference counted: ComponentLoader::load() hands out shared
    /// pointers, and the library is unloaded when the last one dies. Its destructor
    /// first removes the registrations tagged with this library (destroying the
    /// std::function objects whose code lives in the plugin) and only then calls
    /// astra_rcutils_shared_library_fini(), which dlclose()s it. Instances created
    /// from the library hold an internal reference (§4.4), so a live component can
    /// never observe an unmapped vtable.
    ///
    /// Thread safety: the accessors are read-only and safe; destroying the last
    /// reference while another thread is still creating components from it is a
    /// bug in the caller (the container serializes its operations).
    class ComponentLibrary final
    {
    public:
        using SharedPtr = std::shared_ptr<ComponentLibrary>;

        /// Unregister this library's components, then unload the shared library.
        ~ComponentLibrary();

        ComponentLibrary(const ComponentLibrary&) = delete;
        ComponentLibrary& operator=(const ComponentLibrary&) = delete;

        /// The path load() was called with, verbatim.
        const std::string& path() const noexcept { return path_; }

        /// astra_component_name() of the plugin.
        const std::string& name() const noexcept { return name_; }

        /// astra_component_abi_version() of the plugin (always kAbiVersion here).
        std::uint32_t abi_version() const noexcept { return abi_version_; }

        /// The token ComponentRegistry tags this library's registrations with.
        ///
        /// Public because the owner is what ComponentContainer::unload_component()
        /// removes before it retires the library (docs §4.6).
        const std::string& owner() const noexcept { return owner_; }

    private:
        friend class ComponentLoader;

        using RegisterFunction = void (*)();

        ComponentLibrary(std::string path, std::string owner, astra_rcutils_shared_library_t library, std::string name,
                         std::uint32_t abi_version, RegisterFunction register_function);

        /// Run astra_component_register() again under this library's owner token.
        ///
        /// The hook is called on every load, including a load of an already mapped
        /// library that a container retired earlier; it must therefore be idempotent
        /// (register a name only when the registry does not already have it).
        void run_registration_hook();

        std::string path_;
        /// Token the registry tags this library's registrations with.
        std::string owner_;
        astra_rcutils_shared_library_t library_{};
        std::string name_;
        std::uint32_t abi_version_;
        RegisterFunction register_function_{nullptr};
    };

    /// Opens component plugins and owns their lifetime.
    ///
    /// Loading the same path twice is defined and tested: while a handle from the
    /// first load is alive, the second load returns that same ComponentLibrary
    /// (reference counted, no second dlopen()) and runs its registration hook again,
    /// so a library a container retired is usable again. Once the last handle is
    /// gone the library is dlclose()d; a later load() opens it again (a .so's static
    /// initializers run once per process, which is why the hook is authoritative).
    ///
    /// Thread safety: load(), is_loaded() and loaded_count() may be called from any
    /// thread. One process-wide table (a shared library is a process-wide resource)
    /// is guarded by one mutex, which is held while the plugin is opened, so a
    /// plugin that calls back into load() would deadlock; plugins do not do that.
    class ComponentLoader
    {
    public:
        /// The plugin ABI this build implements; a plugin reporting anything else is
        /// refused with ComponentError(kAbiMismatch).
        static constexpr std::uint32_t kAbiVersion = 1;

        ComponentLoader() = default;
        ~ComponentLoader() = default;

        ComponentLoader(const ComponentLoader&) = delete;
        ComponentLoader& operator=(const ComponentLoader&) = delete;

        /// Open @p library_path, verify its ABI and run its registration hook.
        ///
        /// Errors, each with the handle already released again (no leak):
        ///  - ComponentError(kInvalidArgument) for an empty path;
        ///  - ComponentError(kLibraryLoadFailed) when dlopen() fails;
        ///  - ComponentError(kMissingSymbol) naming the symbol that is absent;
        ///  - ComponentError(kAbiMismatch) naming both versions, checked before
        ///    astra_component_register() runs;
        ///  - ComponentError(kRegistrationFailed) when the hook threw or a static
        ///    registration was rejected (a duplicate name).
        std::shared_ptr<ComponentLibrary> load(const std::string& library_path);

        /// True while @p library_path is mapped in this process (a live handle).
        ///
        /// A component container keeps a retired library mapped until the container
        /// is destroyed, because its node still holds weak references to entities
        /// whose code lives in that library (docs §4.6). So this answers "is the code
        /// still here", not "is a component from it loaded".
        bool is_mapped(const std::string& library_path) const;

        /// Number of paths currently mapped.
        std::size_t mapped_count() const;

    private:
        // The table lives in the module's .cc: it is process-wide, exactly like the
        // registry, so two containers loading the same plugin share one dlopen().
    };

} // namespace astra::components

#endif // ASTRA_COMPONENTS_COMPONENT_LOADER_HPP_
