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
#include "astra/components/component_container.hpp"

#include <algorithm>
#include <exception>
#include <utility>
#include <vector>

#include "astra/components/component_registry.hpp"

namespace astra::components
{

    ComponentContainer::ComponentContainer(rclcpp::Context::SharedPtr context, const std::string& node_name,
                                           const std::string& namespace_) : context_(std::move(context))
    {
        if (!context_)
        {
            throw ComponentError(ComponentErrorCode::kInvalidArgument,
                                 "astra_components: ComponentContainer: the context must not be null");
        }
        node_ = rclcpp::Node::make_shared(node_name, namespace_, context_);
        executor_ = std::make_shared<rclcpp::SingleThreadedExecutor>(context_);
        executor_->add_node(node_);
    }

    ComponentContainer::~ComponentContainer()
    {
        try
        {
            shutdown();
        }
        catch (...)
        {
            // shutdown() has already torn everything down; a destructor cannot report
            // the component callback failure any further (docs §5.6).
        }
    }

    std::shared_ptr<Component> ComponentContainer::load_component(const std::string& library_path,
                                                                  const std::string& component_name)
    {
        if (shut_down_)
        {
            throw ComponentError(ComponentErrorCode::kInvalidState,
                                 "astra_components: ComponentContainer::load_component: the container has "
                                 "already been shut down");
        }
        if (library_path.empty() || component_name.empty())
        {
            throw ComponentError(ComponentErrorCode::kInvalidArgument,
                                 "astra_components: ComponentContainer::load_component: the library path "
                                 "and the component name must not be empty");
        }
        if (components_.find(component_name) != components_.end())
        {
            throw ComponentError(ComponentErrorCode::kComponentAlreadyLoaded,
                                 "astra_components: ComponentContainer::load_component: '" + component_name +
                                     "' is already loaded");
        }

        ComponentLibrary::SharedPtr library = loader_.load(library_path);
        std::shared_ptr<Component> component;
        try
        {
            component = ComponentRegistry::instance().create(component_name, node_);
        }
        catch (...)
        {
            // A library opened only for this call must not stay loaded when the
            // component does not exist: drop the handle and unload it again.
            library.reset();
            throw;
        }
        std::shared_ptr<Component> created = std::move(component);
        components_.emplace(component_name, Entry{created, std::move(library)});
        return created;
    }

    void ComponentContainer::finalize_component(Component& component)
    {
        if (component.state() == LifecycleState::kActive)
        {
            component.deactivate();
        }
        if (component.state() == LifecycleState::kInactive)
        {
            component.cleanup();
        }
        component.shutdown();
    }

    std::size_t ComponentContainer::activate_all()
    {
        if (shut_down_)
        {
            throw ComponentError(ComponentErrorCode::kInvalidState,
                                 "astra_components: ComponentContainer::activate_all: the container has "
                                 "already been shut down");
        }
        std::size_t activated = 0;
        for (auto& entry : components_)
        {
            Component& component = *entry.second.component;
            if (component.state() == LifecycleState::kFinalized)
            {
                throw ComponentError(ComponentErrorCode::kInvalidState,
                                     "astra_components: ComponentContainer::activate_all: component '" + entry.first +
                                         "' is finalized and cannot be activated again");
            }
            if (component.state() == LifecycleState::kUnconfigured)
            {
                component.configure();
            }
            if (component.state() == LifecycleState::kInactive)
            {
                component.activate();
                ++activated;
            }
        }
        return activated;
    }

    void ComponentContainer::unload_component(const std::string& component_name)
    {
        auto entry = components_.find(component_name);
        if (entry == components_.end())
        {
            throw ComponentError(ComponentErrorCode::kNotFound,
                                 "astra_components: ComponentContainer::unload_component: no component "
                                 "named '" +
                                     component_name + "' is loaded");
        }

        // Tear down first: a throwing callback leaves the entry (and therefore the
        // library) exactly where it was instead of half-removing it.
        finalize_component(*entry->second.component);

        // Destroy the instance while the library handle is still held, then decide
        // what happens to the library (docs §4.4 and §4.6).
        std::shared_ptr<Component> component = std::move(entry->second.component);
        ComponentLibrary::SharedPtr library = std::move(entry->second.library);
        components_.erase(entry);
        component.reset();

        // The name must stop being creatable even while other components of the same
        // library are still loaded (docs §3.5).
        ComponentRegistry::instance().unregister_component(component_name, library->owner());

        bool still_used = false;
        for (const auto& other : components_)
        {
            if (other.second.library.get() == library.get())
            {
                still_used = true;
                break;
            }
        }
        if (!still_used)
        {
            retire_library(library);
        }
    }

    void ComponentContainer::retire_library(const ComponentLibrary::SharedPtr& library)
    {
        if (!library)
        {
            return;
        }
        // The registrations are std::function objects whose code lives in the plugin;
        // destroying them while it is mapped is required (§4.4). Create() afterwards
        // reports kNotFound instead of calling unmapped code.
        ComponentRegistry::instance().unregister_library(library->owner());
        if (std::find(deferred_libraries_.begin(), deferred_libraries_.end(), library) == deferred_libraries_.end())
        {
            deferred_libraries_.push_back(library);
        }
    }

    void ComponentContainer::shutdown()
    {
        if (shut_down_)
        {
            return;
        }
        shut_down_ = true;

        // 1. Stop the executor. It may only run callbacks on the caller's thread, so
        //    cancel() plus detaching the node is enough to guarantee no callback is in
        //    flight when the components below are destroyed.
        executor_->cancel();
        std::exception_ptr first_failure;
        try
        {
            executor_->remove_node(node_);
        }
        catch (...)
        {
            first_failure = std::current_exception();
        }

        // 2. Finalize every component, continuing after a failing callback so one
        //    broken component cannot keep the others loaded.
        for (auto& entry : components_)
        {
            try
            {
                finalize_component(*entry.second.component);
            }
            catch (...)
            {
                if (!first_failure)
                {
                    first_failure = std::current_exception();
                }
            }
        }

        // 3. Destroy every instance. The libraries are only *retired* here: their
        //    dlclose() belongs to the member destruction below, which runs after the
        //    node (and the weak entity registrations it owns) is gone (§4.6).
        std::vector<std::shared_ptr<Component>> components;
        components.reserve(components_.size());
        for (auto& entry : components_)
        {
            components.push_back(std::move(entry.second.component));
            retire_library(entry.second.library);
            entry.second.library.reset();
        }
        components_.clear();
        components.clear();

        if (first_failure)
        {
            std::rethrow_exception(first_failure);
        }
    }

    std::size_t ComponentContainer::spin_once(std::chrono::nanoseconds timeout)
    {
        if (shut_down_)
        {
            return 0;
        }
        return executor_->spin_once(timeout);
    }

    std::shared_ptr<Component> ComponentContainer::component(const std::string& name) const
    {
        const auto entry = components_.find(name);
        return entry == components_.end() ? nullptr : entry->second.component;
    }

    bool ComponentContainer::is_component_loaded(const std::string& name) const
    {
        return components_.find(name) != components_.end();
    }

} // namespace astra::components
