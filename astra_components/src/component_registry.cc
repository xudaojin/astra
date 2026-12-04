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
#include "astra/components/component_registry.hpp"

#include <algorithm>
#include <exception>
#include <string>
#include <utility>

namespace astra::components
{
    namespace
    {

        /// The library whose registrations are currently being collected. One per
        /// process, like the registry itself (the module is SHARED, docs/03 D12).
        thread_local std::string g_current_library;

    } // namespace

    ComponentRegistry& ComponentRegistry::instance()
    {
        // Function-local static in a shared library: all loaders/plugins of this
        // process share this one table, which is the D12 requirement.
        static ComponentRegistry registry;
        return registry;
    }

    bool ComponentRegistry::register_impl(const std::string& name, ComponentFactory factory, bool record_failure)
    {
        if (name.empty())
        {
            throw ComponentError(ComponentErrorCode::kInvalidArgument,
                                 "astra_components: ComponentRegistry: the component name must not be empty");
        }
        if (!factory)
        {
            throw ComponentError(ComponentErrorCode::kInvalidArgument,
                                 "astra_components: ComponentRegistry: the factory of '" + name +
                                     "' must not be empty");
        }

        std::lock_guard<std::mutex> lock(mutex_);
        if (entries_.find(name) != entries_.end())
        {
            if (record_failure && !g_current_library.empty())
            {
                registration_failures_.emplace_back(g_current_library, name);
            }
            return false;
        }
        entries_.emplace(name, Entry{std::move(factory), g_current_library});
        return true;
    }

    void ComponentRegistry::register_component(const std::string& name, ComponentFactory factory)
    {
        if (!register_impl(name, std::move(factory), false))
        {
            throw ComponentError(ComponentErrorCode::kAlreadyRegistered,
                                 "astra_components: ComponentRegistry::register_component: '" + name +
                                     "' is already registered");
        }
    }

    bool ComponentRegistry::try_register_component(const std::string& name, ComponentFactory factory)
    {
        try
        {
            return register_impl(name, std::move(factory), true);
        }
        catch (const ComponentError&)
        {
            // Static registration must not throw out of a shared library initializer.
            return false;
        }
    }

    std::shared_ptr<Component> ComponentRegistry::create(const std::string& name, rclcpp::Node::SharedPtr node)
    {
        if (name.empty())
        {
            throw ComponentError(ComponentErrorCode::kInvalidArgument,
                                 "astra_components: ComponentRegistry::create: the component name must not "
                                 "be empty");
        }

        ComponentFactory factory;
        std::shared_ptr<void> keepalive;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            const auto entry = entries_.find(name);
            if (entry == entries_.end())
            {
                std::string available;
                for (const auto& registered : entries_)
                {
                    if (!available.empty())
                    {
                        available += ", ";
                    }
                    available += registered.first;
                }
                throw ComponentError(ComponentErrorCode::kNotFound,
                                     "astra_components: ComponentRegistry::create: no component named '" + name +
                                         "' (registered: " + (available.empty() ? "none" : available) + ")");
            }
            factory = entry->second.factory;
            if (!entry->second.library.empty())
            {
                const auto known = keepalives_.find(entry->second.library);
                if (known != keepalives_.end())
                {
                    keepalive = known->second.lock();
                }
                if (!keepalive)
                {
                    throw ComponentError(ComponentErrorCode::kNotFound,
                                         "astra_components: ComponentRegistry::create: the library that "
                                         "registered '" +
                                             name + "' is no longer loaded");
                }
            }
        }

        // The factory runs outside the lock: a factory that looks the registry up
        // again (a component composing another one) must not deadlock.
        std::shared_ptr<Component> component = factory(node);
        if (!component)
        {
            throw ComponentError(ComponentErrorCode::kNullComponent,
                                 "astra_components: ComponentRegistry::create: the factory of '" + name +
                                     "' returned a null component");
        }
        // Always the registry's node, even if the factory ignored the argument.
        component->attach_node(node);
        if (!keepalive)
        {
            return component;
        }

        // Hold the plugin library for exactly as long as the instance exists. The
        // deleter destroys the component first and releases the library second, so
        // the vtable is unmapped only after the destructor ran (docs §4.4).
        //
        // The raw pointer is read *before* the capture moves the shared_ptr: function
        // argument evaluation order is unspecified, and the moved-from pointer would
        // make this an empty (null) result.
        Component* const raw = component.get();
        return std::shared_ptr<Component>(
            raw,
            [owned = std::move(component), keepalive = std::move(keepalive)](Component*) mutable
            {
                owned.reset();
                keepalive.reset();
            });
    }

    std::vector<std::string> ComponentRegistry::names() const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<std::string> result;
        result.reserve(entries_.size());
        for (const auto& entry : entries_)
        {
            result.push_back(entry.first);
        }
        return result;
    }

    bool ComponentRegistry::contains(const std::string& name) const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return entries_.find(name) != entries_.end();
    }

    std::size_t ComponentRegistry::size() const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return entries_.size();
    }

    void ComponentRegistry::set_library_keepalive(const std::string& library, std::shared_ptr<void> keepalive)
    {
        if (library.empty())
        {
            throw ComponentError(ComponentErrorCode::kInvalidArgument,
                                 "astra_components: ComponentRegistry::set_library_keepalive: the library "
                                 "token must not be empty");
        }
        if (!keepalive)
        {
            throw ComponentError(ComponentErrorCode::kInvalidArgument,
                                 "astra_components: ComponentRegistry::set_library_keepalive: the "
                                 "keepalive of '" +
                                     library + "' must not be null");
        }
        std::lock_guard<std::mutex> lock(mutex_);
        keepalives_[library] = std::move(keepalive);
    }

    bool ComponentRegistry::unregister_component(const std::string& name, const std::string& library) noexcept
    {
        try
        {
            std::lock_guard<std::mutex> lock(mutex_);
            const auto entry = entries_.find(name);
            if (entry == entries_.end() || entry->second.library != library)
            {
                return false;
            }
            entries_.erase(entry);
            return true;
        }
        catch (...)
        {
            return false;
        }
    }

    std::size_t ComponentRegistry::unregister_library(const std::string& library) noexcept
    {
        try
        {
            std::lock_guard<std::mutex> lock(mutex_);
            std::size_t removed = 0;
            for (auto entry = entries_.begin(); entry != entries_.end();)
            {
                if (entry->second.library == library)
                {
                    entry = entries_.erase(entry);
                    ++removed;
                }
                else
                {
                    ++entry;
                }
            }
            keepalives_.erase(library);
            registration_failures_.erase(std::remove_if(registration_failures_.begin(), registration_failures_.end(),
                                                        [&library](const std::pair<std::string, std::string>& failure)
                                                        { return failure.first == library; }),
                                         registration_failures_.end());
            return removed;
        }
        catch (...)
        {
            return 0;
        }
    }

    std::size_t ComponentRegistry::library_component_count(const std::string& library) const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        std::size_t count = 0;
        for (const auto& entry : entries_)
        {
            if (entry.second.library == library)
            {
                ++count;
            }
        }
        return count;
    }

    std::vector<std::string> ComponentRegistry::take_registration_failures(const std::string& library)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<std::string> failures;
        std::vector<std::pair<std::string, std::string>> remaining;
        remaining.reserve(registration_failures_.size());
        for (auto& failure : registration_failures_)
        {
            if (failure.first == library)
            {
                failures.push_back(std::move(failure.second));
            }
            else
            {
                remaining.push_back(std::move(failure));
            }
        }
        registration_failures_ = std::move(remaining);
        return failures;
    }

    ScopedRegistrationOwner::ScopedRegistrationOwner(std::string library) : previous_(g_current_library)
    {
        g_current_library = std::move(library);
    }

    ScopedRegistrationOwner::~ScopedRegistrationOwner() { g_current_library = std::move(previous_); }

    ComponentRegistration::ComponentRegistration(const char* name, ComponentFactory factory)
    {
        ComponentRegistry::instance().try_register_component(name != nullptr ? name : "", std::move(factory));
    }

} // namespace astra::components
