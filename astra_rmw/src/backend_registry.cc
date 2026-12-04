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
#include "astra/rmw/backend_registry.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "astra/rcutils/error_handling.hpp"
#include "astra/rcutils/shared_library.hpp"

namespace astra
{
    namespace rmw
    {
        namespace
        {

            constexpr const char* kCreateSymbol = "astra_rmw_backend_create";
            constexpr const char* kDestroySymbol = "astra_rmw_backend_destroy";
            constexpr const char* kAbiVersionSymbol = "astra_rmw_backend_abi_version";

            /// The calling thread's rcutils error message, as a self contained string.
            ///
            /// Called immediately after a failing rcutils call: the state is thread local and
            /// overwritten by the next failure.
            std::string LastRcutilsError()
            {
                const astra_rcutils_error_state_t* state = astra_rcutils_get_error_state();
                if (state == nullptr || state->message == nullptr)
                {
                    return "no loader error text available";
                }
                return std::string(state->message);
            }

            /// Owning wrapper around astra_rcutils_shared_library_t.
            ///
            /// Every early return of LoadLibrary() drops the wrapper, which unloads the
            /// library: the "a failed load must not leak the handle" rule is a property of
            /// this type, not of the individual error paths.
            class LoadedLibrary
            {
            public:
                LoadedLibrary() : handle_(astra_rcutils_get_zero_initialized_shared_library()) {}
                ~LoadedLibrary() { (void)astra_rcutils_shared_library_fini(&handle_); }

                LoadedLibrary(const LoadedLibrary&) = delete;
                LoadedLibrary& operator=(const LoadedLibrary&) = delete;

                astra_rcutils_ret_t Init() { return astra_rcutils_shared_library_init(&handle_); }
                astra_rcutils_ret_t Load(const std::string& path)
                {
                    return astra_rcutils_shared_library_load(&handle_, path.c_str());
                }
                astra_rcutils_ret_t Unload() { return astra_rcutils_shared_library_unload(&handle_); }
                astra_rcutils_ret_t GetSymbol(const char* name, void** symbol)
                {
                    return astra_rcutils_shared_library_get_symbol(&handle_, name, symbol);
                }

            private:
                astra_rcutils_shared_library_t handle_;
            };

            /// One registered backend and, for a plugin, the library its object lives in.
            struct Entry
            {
                std::string name;
                Backend* backend{nullptr};
                /// The plugin's astra_rmw_backend_destroy(); null for a Register()ed backend,
                /// which is owned by a unique_ptr default_deleter instead.
                BackendDestroyFunction destroy{nullptr};
                /// Non-null only for a plugin. Closes the mapping after the object is gone.
                std::shared_ptr<LoadedLibrary> library;
            };

        } // namespace

        struct BackendRegistry::Impl
        {
            mutable std::mutex mutex;
            /// std::less<> makes find(std::string_view) a heterogeneous lookup.
            std::map<std::string, Entry, std::less<>> entries;
        };

        BackendRegistry& BackendRegistry::Instance()
        {
            // Function local static: thread safe initialization, destroyed at exit, which
            // runs UnloadAll() and therefore never leaves a plugin mapped after main().
            static BackendRegistry registry;
            return registry;
        }

        BackendRegistry::BackendRegistry() : impl_(new Impl()) {}

        BackendRegistry::~BackendRegistry() { (void)UnloadAll(); }

        Result BackendRegistry::Register(std::string name, std::unique_ptr<Backend> backend)
        {
            if (backend == nullptr)
            {
                return Result::Error(ErrorCode::kInvalidArgument,
                                     "astra_rmw: BackendRegistry::Register: 'backend' must not be null");
            }
            if (name.empty())
            {
                return Result::Error(ErrorCode::kInvalidArgument,
                                     "astra_rmw: BackendRegistry::Register: 'name' must not be empty");
            }

            bool inserted = false;
            {
                std::lock_guard<std::mutex> lock(impl_->mutex);
                if (impl_->entries.find(name) == impl_->entries.end())
                {
                    try
                    {
                        Entry entry;
                        entry.name = name;
                        entry.backend = backend.get();
                        inserted = impl_->entries.emplace(name, std::move(entry)).second;
                    }
                    catch (const std::bad_alloc&)
                    {
                        return Result::Error(ErrorCode::kBackendFailure,
                                             "astra_rmw: BackendRegistry::Register: out of memory while "
                                             "registering backend '" +
                                                 name + "'");
                    }
                }
            }
            if (!inserted)
            {
                // The unique_ptr still owns the instance: this error path destroys it.
                return Result::Error(ErrorCode::kAlreadyExists,
                                     "astra_rmw: BackendRegistry::Register: backend '" + name +
                                         "' is already registered");
            }
            backend.release();
            return Result::Ok();
        }

        Result BackendRegistry::LoadLibrary(const std::string& path)
        {
            if (path.empty())
            {
                return Result::Error(ErrorCode::kInvalidArgument,
                                     "astra_rmw: BackendRegistry::LoadLibrary: 'path' must not be empty");
            }

            auto library = std::make_shared<LoadedLibrary>();
            if (library->Init() != ASTRA_RCUTILS_RET_OK)
            {
                return Result::Error(ErrorCode::kBackendFailure,
                                     "astra_rmw: BackendRegistry::LoadLibrary: cannot initialize the library "
                                     "handle: " +
                                         LastRcutilsError());
            }
            if (library->Load(path) != ASTRA_RCUTILS_RET_OK)
            {
                return Result::Error(ErrorCode::kNotFound,
                                     "astra_rmw: BackendRegistry::LoadLibrary: cannot "
                                     "load '" +
                                         path + "': " + LastRcutilsError());
            }

            void* create_symbol = nullptr;
            if (library->GetSymbol(kCreateSymbol, &create_symbol) != ASTRA_RCUTILS_RET_OK)
            {
                return Result::Error(ErrorCode::kBackendFailure,
                                     "astra_rmw: BackendRegistry::LoadLibrary: '" + path + "' does not export " +
                                         kCreateSymbol + ": " + LastRcutilsError());
            }
            void* destroy_symbol = nullptr;
            if (library->GetSymbol(kDestroySymbol, &destroy_symbol) != ASTRA_RCUTILS_RET_OK)
            {
                return Result::Error(ErrorCode::kBackendFailure,
                                     "astra_rmw: BackendRegistry::LoadLibrary: '" + path + "' does not export " +
                                         kDestroySymbol + ": " + LastRcutilsError());
            }
            void* abi_symbol = nullptr;
            if (library->GetSymbol(kAbiVersionSymbol, &abi_symbol) != ASTRA_RCUTILS_RET_OK)
            {
                return Result::Error(ErrorCode::kBackendFailure,
                                     "astra_rmw: BackendRegistry::LoadLibrary: '" + path + "' does not export " +
                                         kAbiVersionSymbol + ": " + LastRcutilsError());
            }

            const auto create = reinterpret_cast<BackendCreateFunction>(create_symbol);
            const auto destroy = reinterpret_cast<BackendDestroyFunction>(destroy_symbol);
            const auto abi_version = reinterpret_cast<BackendAbiVersionFunction>(abi_symbol);

            const std::uint32_t reported_abi = abi_version();
            if (reported_abi != kBackendAbiVersion)
            {
                return Result::Error(ErrorCode::kProtocolVersionMismatch,
                                     "astra_rmw: BackendRegistry::LoadLibrary: '" + path +
                                         "' reports backend ABI version " + std::to_string(reported_abi) +
                                         " but this astra_rmw requires " + std::to_string(kBackendAbiVersion) +
                                         "; rebuild the plugin against these headers");
            }

            Backend* backend = nullptr;
            try
            {
                backend = create();
            }
            catch (const std::exception& error)
            {
                return Result::Error(ErrorCode::kBackendFailure,
                                     "astra_rmw: BackendRegistry::LoadLibrary: " + std::string(kCreateSymbol) +
                                         "() of '" + path + "' threw: " + error.what());
            }
            catch (...)
            {
                return Result::Error(ErrorCode::kBackendFailure,
                                     "astra_rmw: BackendRegistry::LoadLibrary: " + std::string(kCreateSymbol) +
                                         "() of '" + path + "' threw a non standard exception");
            }
            if (backend == nullptr)
            {
                return Result::Error(ErrorCode::kBackendFailure,
                                     "astra_rmw: BackendRegistry::LoadLibrary: " + std::string(kCreateSymbol) +
                                         "() of '" + path + "' returned null");
            }

            // From here on the instance lives in the plugin: every failure path destroys it
            // before the local 'library' closes the mapping.
            const char* reported_name = backend->Name();
            if (reported_name == nullptr || reported_name[0] == '\0')
            {
                destroy(backend);
                return Result::Error(ErrorCode::kBackendFailure,
                                     "astra_rmw: BackendRegistry::LoadLibrary: the backend of '" + path +
                                         "' reports an empty name");
            }
            const std::string name(reported_name);

            bool registered = false;
            bool duplicate = false;
            {
                std::lock_guard<std::mutex> lock(impl_->mutex);
                if (impl_->entries.find(name) != impl_->entries.end())
                {
                    duplicate = true;
                }
                else
                {
                    try
                    {
                        Entry entry;
                        entry.name = name;
                        entry.backend = backend;
                        entry.destroy = destroy;
                        // The entry carries no library handle while the map may still throw:
                        // closing the .so under a live backend object would be undefined.
                        const auto inserted = impl_->entries.emplace(name, std::move(entry));
                        if (inserted.second)
                        {
                            inserted.first->second.library = std::move(library);
                            registered = true;
                        }
                        else
                        {
                            duplicate = true;
                        }
                    }
                    catch (const std::bad_alloc&)
                    {
                        registered = false;
                    }
                }
            }

            if (!registered)
            {
                // Destroy first, close the mapping afterwards (the object's code lives there).
                destroy(backend);
                if (duplicate)
                {
                    return Result::Error(ErrorCode::kAlreadyExists,
                                         "astra_rmw: BackendRegistry::LoadLibrary: '" + path + "' registers backend '" +
                                             name + "', which is already registered");
                }
                return Result::Error(ErrorCode::kBackendFailure,
                                     "astra_rmw: BackendRegistry::LoadLibrary: out of memory while "
                                     "registering backend '" +
                                         name + "' from '" + path + "'");
            }
            return Result::Ok();
        }

        Backend* BackendRegistry::Find(std::string_view name)
        {
            std::lock_guard<std::mutex> lock(impl_->mutex);
            const auto it = impl_->entries.find(name);
            return it == impl_->entries.end() ? nullptr : it->second.backend;
        }

        std::vector<std::string> BackendRegistry::Names() const
        {
            std::lock_guard<std::mutex> lock(impl_->mutex);
            std::vector<std::string> names;
            names.reserve(impl_->entries.size());
            for (const auto& item : impl_->entries)
            {
                names.push_back(item.first);
            }
            return names;
        }

        Result BackendRegistry::UnloadAll()
        {
            std::map<std::string, Entry, std::less<>> drained;
            {
                std::lock_guard<std::mutex> lock(impl_->mutex);
                drained.swap(impl_->entries);
            }

            Result first_error = Result::Ok();
            for (auto& item : drained)
            {
                Entry& entry = item.second;
                if (entry.backend != nullptr)
                {
                    if (entry.backend->IsInitialized())
                    {
                        // Destruction path: a backend that cannot shut down cleanly must not stop
                        // the others from being torn down.
                        (void)entry.backend->Shutdown();
                    }
                    if (entry.destroy != nullptr)
                    {
                        entry.destroy(entry.backend);
                    }
                    else
                    {
                        delete entry.backend;
                    }
                    entry.backend = nullptr;
                }
                if (entry.library != nullptr)
                {
                    if (entry.library->Unload() != ASTRA_RCUTILS_RET_OK && first_error)
                    {
                        first_error = Result::Error(ErrorCode::kBackendFailure,
                                                    "astra_rmw: BackendRegistry::UnloadAll: cannot close the "
                                                    "library of backend '" +
                                                        entry.name + "': " + LastRcutilsError());
                    }
                    entry.library.reset();
                }
            }
            return first_error;
        }

    } // namespace rmw
} // namespace astra
