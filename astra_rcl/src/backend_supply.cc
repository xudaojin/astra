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
#include "astra/rcl/detail/state.hpp"

#include <dlfcn.h>
#include <unistd.h>

#include <cstddef>
#include <cstdlib>
#include <exception>
#include <string>
#include <utility>
#include <vector>

#include "astra/rmw/backend_registry.hpp"

namespace astra
{
    namespace rcl
    {
        namespace
        {

            /// Set once the supply is destroyed, so a lease that outlives the store (a leaked
            /// context at process exit) never touches freed state.
            std::atomic<bool> g_supply_destroyed{false};

            constexpr char kPluginPrefix[] = "libastra_rmw_";
            constexpr char kPluginSuffix[] = "_cpp.so";

            std::string PluginFileName(const std::string& backend_name)
            {
                return std::string(kPluginPrefix) + backend_name + kPluginSuffix;
            }

            /// Address used only to ask the loader which object this code lives in.
            const char kLibraryTag[] = "astra::rcl";

            /// Directory of the running executable, empty when it cannot be resolved.
            std::string ExecutableDirectory()
            {
                char buffer[4096];
                const ssize_t length = ::readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
                if (length <= 0)
                {
                    return std::string();
                }
                buffer[length] = '\0';
                const std::string path(buffer);
                const std::size_t slash = path.rfind('/');
                return (slash == std::string::npos) ? std::string() : path.substr(0, slash);
            }

            /// Directory holding this shared library, empty when the loader cannot say.
            std::string LibraryDirectory()
            {
                Dl_info info{};
                if (::dladdr(static_cast<const void*>(kLibraryTag), &info) == 0)
                {
                    return std::string();
                }
                if (info.dli_fname == nullptr)
                {
                    return std::string();
                }
                const std::string path(info.dli_fname);
                const std::size_t slash = path.rfind('/');
                return (slash == std::string::npos) ? std::string() : path.substr(0, slash);
            }

            /// Every path rcl tries for @p backend_name, in order. A non-empty
            /// @p library_path wins outright: an explicit path is never second-guessed.
            ///
            /// The search is anchored on where the process actually lives, so a build-tree
            /// binary works without environment variables: the backend plugin sits in
            /// <build>/astra_rmw_<name>_cpp/ next to the executable's parent directory,
            /// while an installed layout puts everything in <prefix>/lib.
            std::vector<std::string> CandidatePaths(const std::string& backend_name, const std::string& library_path)
            {
                std::vector<std::string> candidates;
                if (!library_path.empty())
                {
                    candidates.push_back(library_path);
                    return candidates;
                }

                const std::string file_name = PluginFileName(backend_name);
                const std::string module_directory = "astra_rmw_" + backend_name + "_cpp";

                const auto add_unique = [&candidates](const std::string& path)
                {
                    if (path.empty())
                    {
                        return;
                    }
                    for (const std::string& existing : candidates)
                    {
                        if (existing == path)
                        {
                            return;
                        }
                    }
                    candidates.push_back(path);
                };

                const char* const directory = std::getenv(ASTRA_RCL_BACKEND_LIBRARY_DIR_ENV);
                if (directory != nullptr && directory[0] != '\0')
                {
                    std::string from_environment(directory);
                    if (from_environment.back() != '/')
                    {
                        from_environment.push_back('/');
                    }
                    add_unique(from_environment + file_name);
                }

                for (const std::string& base : {ExecutableDirectory(), LibraryDirectory()})
                {
                    if (base.empty())
                    {
                        continue;
                    }
                    add_unique(base + "/" + file_name); // co-located
                    add_unique(base + "/" + module_directory + "/" + file_name); // build tree, from lib dir
                    add_unique(base + "/../" + module_directory + "/" + file_name); // build tree, from bin dir
                    add_unique(base + "/../lib/" + file_name); // installed: bin -> lib
                }

                // Bare name: the dynamic loader searches its own default paths
                // (LD_LIBRARY_PATH, /etc/ld.so.cache, the RUNPATH of this library).
                add_unique(file_name);
                return candidates;
            }

        } // namespace

        BackendLease::BackendLease(std::string name, rmw::Backend* backend, std::string domain) :
            name_(std::move(name)), backend_(backend), domain_(std::move(domain))
        {
        }

        BackendLease::~BackendLease()
        {
            if (g_supply_destroyed.load(std::memory_order_acquire))
            {
                return;
            }
            BackendSupply::Instance().Release(name_);
        }

        BackendSupply& BackendSupply::Instance()
        {
            static BackendSupply supply;
            return supply;
        }

        BackendSupply::~BackendSupply() { ShutdownAll(); }

        void BackendSupply::ShutdownAll() noexcept
        {
            g_supply_destroyed.store(true, std::memory_order_release);
            std::vector<rmw::Backend*> backends;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                for (const auto& entry : entries_)
                {
                    backends.push_back(entry->backend);
                }
                entries_.clear();
            }
            for (rmw::Backend* backend : backends)
            {
                try
                {
                    static_cast<void>(backend->Shutdown());
                }
                catch (...)
                {
                    // A destructor path may never throw.
                }
            }
        }

        astra_rcl_ret_t BackendSupply::Acquire(const std::string& name, const std::string& library_path,
                                               const std::string& domain, std::string* error,
                                               std::unique_ptr<BackendLease>* out)
        {
            rmw::BackendRegistry& registry = rmw::BackendRegistry::Instance();

            // One lock for the whole find-load-initialize sequence: two contexts racing to
            // initialize the same backend would otherwise both call Init(), and the second
            // one would silently run in the first one's domain.
            std::lock_guard<std::mutex> lock(mutex_);

            for (const auto& candidate : entries_)
            {
                if (candidate->name != name)
                {
                    continue;
                }
                if (candidate->domain != domain)
                {
                    *error = "backend '" + name + "' is already initialized in domain '" + candidate->domain +
                        "'; this context asked for domain '" + domain +
                        "' (one domain per process: the participant of a backend is process wide)";
                    return ASTRA_RCL_RET_INVALID_STATE;
                }
                ++candidate->holds;
                *out = std::make_unique<BackendLease>(name, candidate->backend, domain);
                return ASTRA_RCL_RET_OK;
            }

            rmw::Backend* backend = registry.Find(name);
            std::string attempts;
            if (backend == nullptr)
            {
                for (const std::string& candidate : CandidatePaths(name, library_path))
                {
                    const rmw::Result loaded = registry.LoadLibrary(candidate);
                    if (!attempts.empty())
                    {
                        attempts.append("; ");
                    }
                    if (loaded)
                    {
                        // A plugin registers under the name it reports, which may differ from
                        // the requested one; Find() after the load is the only reliable probe.
                        backend = registry.Find(name);
                        if (backend != nullptr)
                        {
                            attempts.append(candidate).append(" -> loaded");
                            break;
                        }
                        // Loading a library that registers *another* backend is not a failure:
                        // the candidate list routinely contains every backend this build
                        // produced, and the requested one may come later. Keep looking.
                        std::string known;
                        for (const std::string& registered_name : registry.Names())
                        {
                            if (!known.empty())
                            {
                                known.append(", ");
                            }
                            known.append("'").append(registered_name).append("'");
                        }
                        attempts.append(candidate)
                            .append(" -> loaded, registers ")
                            .append(known.empty() ? "nothing" : known);
                        continue;
                    }
                    attempts.append(candidate)
                        .append(" -> ")
                        .append(loaded.code_name())
                        .append(": ")
                        .append(loaded.message);
                }
            }

            if (backend == nullptr)
            {
                const char* const directory = std::getenv(ASTRA_RCL_BACKEND_LIBRARY_DIR_ENV);
                const bool have_directory = directory != nullptr && directory[0] != '\0';
                *error = "no backend named '" + name + "' is registered in this process and no library could be loaded";
                if (library_path.empty() && !have_directory)
                {
                    *error += std::string("; ") + ASTRA_RCL_BACKEND_LIBRARY_DIR_ENV + " is not set";
                }
                *error += "; tried: " + (attempts.empty() ? std::string("nothing") : attempts);
                return ASTRA_RCL_RET_NOT_FOUND;
            }

            entries_.push_back(std::make_unique<Entry>());
            Entry* entry = entries_.back().get();
            entry->name = name;
            entry->backend = backend;

            rmw::BackendOptions options;
            options.domain = domain;
            options.log_sink.log = &ForwardBackendLog;
            // The name string must stay valid for the whole mapping lifetime, which is why
            // the LogSink gets the address of the string owned by this entry.
            options.log_sink.user_data = &entry->name;

            rmw::Result initialized = rmw::Result::Ok();
            try
            {
                initialized = backend->Init(options);
            }
            catch (const std::exception& failure)
            {
                initialized = rmw::Result::Error(rmw::ErrorCode::kBackendFailure, failure.what());
            }
            if (!initialized)
            {
                entries_.pop_back();
                *error = "backend '" + name + "' refused Init: " + initialized.code_name() + ": " + initialized.message;
                return RmwCodeToRet(initialized.code);
            }

            entry->domain = domain;
            entry->holds = 1;
            *out = std::make_unique<BackendLease>(name, backend, domain);
            return ASTRA_RCL_RET_OK;
        }

        void BackendSupply::Release(const std::string& name) noexcept
        {
            rmw::Backend* backend = nullptr;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                for (std::size_t index = 0; index < entries_.size(); ++index)
                {
                    Entry* entry = entries_[index].get();
                    if (entry->name != name)
                    {
                        continue;
                    }
                    if (--entry->holds > 0)
                    {
                        return;
                    }
                    backend = entry->backend;
                    entries_.erase(entries_.begin() + static_cast<std::ptrdiff_t>(index));
                    break;
                }
            }
            if (backend == nullptr)
            {
                return;
            }
            // The last context of this backend is gone: shut the vendor runtime down so a
            // later context starts from a fresh, correctly configured backend.
            try
            {
                static_cast<void>(backend->Shutdown());
            }
            catch (...)
            {
                // Release() runs from destructors and must never throw.
            }
        }

    } // namespace rcl
} // namespace astra