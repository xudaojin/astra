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
#include "astra/components/component_loader.hpp"

#include <atomic>
#include <cstdint>
#include <exception>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "astra/components/component_registry.hpp"
#include "astra/rcutils/error_handling.hpp"

namespace astra::components
{
    namespace
    {

        using NameFunction = const char* (*)();
        using RegisterFunction = void (*)();
        using AbiVersionFunction = std::uint32_t (*)();

        /// Unique token per load: two ComponentLibrary objects for the same path (which
        /// can only happen after a full unload) must not remove each other's entries.
        std::atomic<std::uint64_t> g_next_owner{0};

        /// The process-wide table of mapped libraries. Every ComponentLoader shares it:
        /// a .so is a process-wide resource, so two containers that load the same plugin
        /// must get the same ComponentLibrary (and therefore the same registrations).
        struct LoaderTable
        {
            std::mutex mutex;
            /// Weak: the caller's handle owns the library. Expired entries are pruned.
            std::map<std::string, std::weak_ptr<ComponentLibrary>> loaded;
        };

        LoaderTable& Table()
        {
            static LoaderTable table;
            return table;
        }

        /// The calling thread's astra_rcutils error text, for the message of a failed
        /// dlopen().
        std::string LastError()
        {
            const astra_rcutils_error_state_t* state = astra_rcutils_get_error_state();
            if (state == nullptr || state->message == nullptr)
            {
                return "no error state was reported";
            }
            return std::string(state->message);
        }

        /// RAII owner of the astra_rcutils library handle: every error path below ends
        /// in ~SharedLibraryHandle, so a failed load never leaks the dlopen() handle.
        class SharedLibraryHandle
        {
        public:
            SharedLibraryHandle()
            {
                handle_ = astra_rcutils_get_zero_initialized_shared_library();
                const astra_rcutils_ret_t ret = astra_rcutils_shared_library_init(&handle_);
                if (ret != ASTRA_RCUTILS_RET_OK)
                {
                    throw ComponentError(ComponentErrorCode::kLibraryLoadFailed,
                                         "astra_components: ComponentLoader::load: the library handle could not "
                                         "be initialized: " +
                                             LastError());
                }
            }

            ~SharedLibraryHandle()
            {
                // A released handle is zero-initialized and fini() is idempotent.
                astra_rcutils_shared_library_fini(&handle_);
            }

            SharedLibraryHandle(const SharedLibraryHandle&) = delete;
            SharedLibraryHandle& operator=(const SharedLibraryHandle&) = delete;

            astra_rcutils_shared_library_t* get() noexcept { return &handle_; }

            /// Move the handle out; the destructor then sees the zero-initialized one.
            astra_rcutils_shared_library_t release() noexcept
            {
                astra_rcutils_shared_library_t released = handle_;
                handle_ = astra_rcutils_get_zero_initialized_shared_library();
                return released;
            }

        private:
            astra_rcutils_shared_library_t handle_{};
        };

        template <typename Function>
        Function ResolveSymbol(astra_rcutils_shared_library_t* library, const char* symbol, const std::string& path)
        {
            void* address = nullptr;
            const astra_rcutils_ret_t ret = astra_rcutils_shared_library_get_symbol(library, symbol, &address);
            if (ret != ASTRA_RCUTILS_RET_OK || address == nullptr)
            {
                throw ComponentError(ComponentErrorCode::kMissingSymbol,
                                     "astra_components: ComponentLoader::load: '" + path +
                                         "' does not export the plugin symbol '" + symbol + "'");
            }
            return reinterpret_cast<Function>(address);
        }

        /// Call a plugin's registration hook under @p owner and reject duplicate names.
        ///
        /// The hook is called on every load (not only the first one), so the contract is
        /// that it must be idempotent: register a name only when the registry does not
        /// already have it. The duplicate path below reports a hook that violated it.
        void InvokeRegistrationHook(const std::string& owner, const std::string& library_path,
                                    RegisterFunction register_function)
        {
            ScopedRegistrationOwner scope(owner);
            try
            {
                register_function();
            }
            catch (const ComponentError&)
            {
                throw;
            }
            catch (const std::exception& failure)
            {
                throw ComponentError(ComponentErrorCode::kRegistrationFailed,
                                     "astra_components: ComponentLoader::load: the registration hook of '" +
                                         library_path + "' threw: " + failure.what());
            }
            catch (...)
            {
                throw ComponentError(ComponentErrorCode::kRegistrationFailed,
                                     "astra_components: ComponentLoader::load: the registration hook of '" +
                                         library_path + "' threw an unknown exception");
            }

            const std::vector<std::string> failures = ComponentRegistry::instance().take_registration_failures(owner);
            if (failures.empty())
            {
                return;
            }
            std::string duplicate_names;
            for (const std::string& name : failures)
            {
                if (!duplicate_names.empty())
                {
                    duplicate_names += ", ";
                }
                duplicate_names += name;
            }
            throw ComponentError(ComponentErrorCode::kRegistrationFailed,
                                 "astra_components: ComponentLoader::load: '" + library_path +
                                     "' tried to register an already taken name: " + duplicate_names);
        }

    } // namespace

    ComponentLibrary::ComponentLibrary(std::string path, std::string owner, astra_rcutils_shared_library_t library,
                                       std::string name, std::uint32_t abi_version,
                                       RegisterFunction register_function) :
        path_(std::move(path)), owner_(std::move(owner)), library_(library), name_(std::move(name)),
        abi_version_(abi_version), register_function_(register_function)
    {
    }

    ComponentLibrary::~ComponentLibrary()
    {
        // Both calls must happen while the plugin is still mapped: the first destroys
        // std::function objects whose manager code lives in the plugin, the second is
        // the dlclose() itself (docs §4.4).
        ComponentRegistry::instance().unregister_library(owner_);
        astra_rcutils_shared_library_fini(&library_);
    }

    void ComponentLibrary::run_registration_hook() { InvokeRegistrationHook(owner_, path_, register_function_); }

    std::shared_ptr<ComponentLibrary> ComponentLoader::load(const std::string& library_path)
    {
        if (library_path.empty())
        {
            throw ComponentError(ComponentErrorCode::kInvalidArgument,
                                 "astra_components: ComponentLoader::load: the library path must not be "
                                 "empty");
        }

        LoaderTable& table = Table();
        std::lock_guard<std::mutex> lock(table.mutex);
        const auto existing = table.loaded.find(library_path);
        if (existing != table.loaded.end())
        {
            if (std::shared_ptr<ComponentLibrary> library = existing->second.lock())
            {
                // Defined duplicate behaviour: the same live library object is returned
                // and its hook runs again, which re-registers a library a container
                // retired after unloading its last component (docs §4.6).
                library->run_registration_hook();
                ComponentRegistry::instance().set_library_keepalive(library->owner(), library);
                return library;
            }
            table.loaded.erase(existing);
        }

        const std::string owner = "astra_components:plugin#" + std::to_string(g_next_owner.fetch_add(1));
        SharedLibraryHandle handle;

        // The plugin's static registrars run inside dlopen(); the scope is still open
        // for astra_component_register(), so both are tagged with this library.
        ScopedRegistrationOwner registration_owner(owner);

        const astra_rcutils_ret_t ret = astra_rcutils_shared_library_load(handle.get(), library_path.c_str());
        if (ret != ASTRA_RCUTILS_RET_OK)
        {
            ComponentRegistry::instance().unregister_library(owner);
            throw ComponentError(ComponentErrorCode::kLibraryLoadFailed,
                                 "astra_components: ComponentLoader::load: dlopen('" + library_path +
                                     "') failed: " + LastError());
        }

        // Everything after a successful dlopen is one rollback unit: the plugin's
        // static initializers may already have registered components, and an exception
        // here must remove them *before* the handle is released (the factories point
        // into the library that is about to be unmapped).
        std::uint32_t abi_version = 0;
        RegisterFunction register_function = nullptr;
        const char* plugin_name = nullptr;
        try
        {
            const NameFunction name_function =
                ResolveSymbol<NameFunction>(handle.get(), "astra_component_name", library_path);
            register_function = ResolveSymbol<RegisterFunction>(handle.get(), "astra_component_register", library_path);
            const AbiVersionFunction abi_function =
                ResolveSymbol<AbiVersionFunction>(handle.get(), "astra_component_abi_version", library_path);

            // The ABI check comes before the hook: no code of an incompatible plugin
            // runs by design.
            abi_version = abi_function();
            if (abi_version != kAbiVersion)
            {
                throw ComponentError(ComponentErrorCode::kAbiMismatch,
                                     "astra_components: ComponentLoader::load: '" + library_path +
                                         "' reports plugin ABI version " + std::to_string(abi_version) +
                                         ", this build implements " + std::to_string(kAbiVersion));
            }

            plugin_name = name_function();
            if (plugin_name == nullptr || *plugin_name == '\0')
            {
                throw ComponentError(ComponentErrorCode::kInvalidPlugin,
                                     "astra_components: ComponentLoader::load: '" + library_path +
                                         "' returned an empty astra_component_name()");
            }

            InvokeRegistrationHook(owner, library_path, register_function);
        }
        catch (...)
        {
            ComponentRegistry::instance().unregister_library(owner);
            throw;
        }

        std::shared_ptr<ComponentLibrary> library(
            new ComponentLibrary(library_path, owner, handle.release(), plugin_name, abi_version, register_function));
        // Every instance created from this library keeps it locked (docs §4.4).
        ComponentRegistry::instance().set_library_keepalive(owner, library);
        table.loaded[library_path] = library;
        return library;
    }

    bool ComponentLoader::is_mapped(const std::string& library_path) const
    {
        LoaderTable& table = Table();
        std::lock_guard<std::mutex> lock(table.mutex);
        const auto entry = table.loaded.find(library_path);
        if (entry == table.loaded.end())
        {
            return false;
        }
        if (entry->second.expired())
        {
            table.loaded.erase(entry);
            return false;
        }
        return true;
    }

    std::size_t ComponentLoader::mapped_count() const
    {
        LoaderTable& table = Table();
        std::lock_guard<std::mutex> lock(table.mutex);
        for (auto entry = table.loaded.begin(); entry != table.loaded.end();)
        {
            if (entry->second.expired())
            {
                entry = table.loaded.erase(entry);
            }
            else
            {
                ++entry;
            }
        }
        return table.loaded.size();
    }

} // namespace astra::components
