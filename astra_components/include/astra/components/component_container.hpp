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
#ifndef ASTRA_COMPONENTS_COMPONENT_CONTAINER_HPP_
#define ASTRA_COMPONENTS_COMPONENT_CONTAINER_HPP_

/// ComponentContainer: the host process of dynamically loaded components
/// (`docs/design/astra_components.md` §3.5).

#include <chrono>
#include <cstddef>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "astra/components/component.hpp"
#include "astra/components/component_loader.hpp"
#include "astra/rclcpp/context.hpp"
#include "astra/rclcpp/executor.hpp"
#include "astra/rclcpp/node.hpp"

namespace astra::components
{

    /// Owns one context, one node, one executor and the components loaded into it.
    ///
    /// A component lives inside the container's node: the node is passed to every
    /// factory, so all entities a component creates belong to that node and run on
    /// the container's executor.
    ///
    /// Destruction order (§4.5), which is also what shutdown() starts:
    ///  1. stop the executor (cancel, detach the node);
    ///  2. finalize every component (deactivate -> cleanup -> shutdown) and destroy
    ///     the instances;
    ///  3. destroy the executor and the node, whose entity registries hold weak
    ///     references to objects whose code lives in the plugins;
    ///  4. release the deferred libraries, which dlclose()s a .so.
    /// Step 3 is why unload_component() does not dlclose() immediately: the node
    /// keeps a weak_ptr to every publisher a component created, and destroying that
    /// control block runs code instantiated in the plugin. The handle therefore
    /// stays with the container until the node is gone (§4.6). An instance created
    /// from a plugin additionally holds its own reference (§4.4), so dlclose() can
    /// never happen while an instance is still alive.
    ///
    /// Thread safety: no method may run concurrently with another one on the same
    /// container. The executor it owns only runs callbacks on the thread that calls
    /// spin_once().
    class ComponentContainer
    {
    public:
        /// Create @p node_name in @p context and the executor that serves it.
        ///
        /// @throws ComponentError(kInvalidArgument) for a null context;
        ///   astra::rclcpp::RCLError when the node cannot be created (invalid context,
        ///   empty name, malformed namespace).
        explicit ComponentContainer(rclcpp::Context::SharedPtr context,
                                    const std::string& node_name = "component_container",
                                    const std::string& namespace_ = "/");

        /// Equivalent to shutdown(); never throws.
        ~ComponentContainer();

        ComponentContainer(const ComponentContainer&) = delete;
        ComponentContainer& operator=(const ComponentContainer&) = delete;

        /// Load @p library_path (if it is not already loaded), create the component
        /// @p component_name from it and hand it the container's node.
        ///
        /// The component is **not** configured or activated; call configure() on the
        /// returned pointer or use activate_all(). Errors:
        ///  - ComponentError(kInvalidArgument) for an empty path or name;
        ///  - ComponentError(kInvalidState) after shutdown();
        ///  - ComponentError(kComponentAlreadyLoaded) when a component with that name
        ///    is already loaded here;
        ///  - every ComponentLoader error for the library itself;
        ///  - ComponentError(kNotFound) when the library does not register that
        ///    component (the message lists the names it does register).
        /// A library loaded by this call is released again when the creation fails, so
        /// a failed load leaves no half-loaded library behind.
        std::shared_ptr<Component> load_component(const std::string& library_path, const std::string& component_name);

        /// Finalize and destroy @p component_name and make its registration unusable.
        ///
        /// Teardown runs deactivate() (if active), cleanup() (if inactive) and
        /// shutdown(), so a component that is still running gets its callbacks in the
        /// documented order. A throwing callback aborts the unload and leaves the
        /// component loaded, so nothing is destroyed half-way.
        ///
        /// When this was the last component of its library, the library's
        /// registrations are removed (Create then reports kNotFound instead of
        /// jumping into a half-forgotten factory) and the dlopen() handle is retired
        /// with the container: the .so stays mapped until the node is destroyed, then
        /// it is dlclose()d (see the class comment and §4.6).
        ///
        /// @throws ComponentError(kNotFound) when no component with that name is
        ///   loaded, and ComponentError(kCallbackFailed) when a lifecycle callback
        ///   threw.
        void unload_component(const std::string& component_name);

        /// Configure and activate every loaded component (in name order).
        ///
        /// Each component that is kUnconfigured is configured, then each kInactive one
        /// is activated; already active components are skipped. Returns the number of
        /// components this call activated. A throwing configure/activate stops the
        /// loop and propagates ComponentError(kCallbackFailed); the components handled
        /// before it keep their new state, the failing one keeps its old state.
        /// ComponentError(kInvalidState) for a component that is already finalized.
        std::size_t activate_all();

        /// Tear every component down (deactivate -> cleanup -> shutdown) and unload
        /// the libraries; load_component() afterwards throws kInvalidState.
        ///
        /// Idempotent. Every component is finalized even when one of the callbacks
        /// throws: the first failure is rethrown after the whole container has been
        /// torn down, so a broken component cannot leak the rest.
        void shutdown();

        /// Run at most one executor round; returns the number of callbacks that ran.
        ///
        /// @p timeout is how long to wait for work (negative waits indefinitely). After
        /// shutdown() it returns 0, because the node is no longer attached.
        std::size_t spin_once(std::chrono::nanoseconds timeout);

        /// The node every component receives.
        const rclcpp::Node::SharedPtr& node() const noexcept { return node_; }

        /// The component loaded under @p name, or null.
        std::shared_ptr<Component> component(const std::string& name) const;

        bool is_component_loaded(const std::string& name) const;

        std::size_t component_count() const noexcept { return components_.size(); }

        /// The loader this container uses (to ask which libraries are still mapped).
        const ComponentLoader& loader() const noexcept { return loader_; }

    private:
        struct Entry
        {
            std::shared_ptr<Component> component;
            ComponentLibrary::SharedPtr library;
        };

        /// deactivate -> cleanup -> shutdown, for unload_component() and shutdown().
        static void finalize_component(Component& component);

        /// Remove the library's registrations (when no loaded component still uses
        /// it) and keep the handle until the members below are destroyed, i.e. until
        /// after the node and the executor are gone.
        void retire_library(const ComponentLibrary::SharedPtr& library);

        rclcpp::Context::SharedPtr context_;
        // Declared *before* node_ and executor_ on purpose: members are destroyed in
        // reverse order, so a retired .so is dlclose()d only after the node (and the
        // weak entity registrations it owns) is gone (§4.6).
        std::vector<ComponentLibrary::SharedPtr> deferred_libraries_;
        rclcpp::Node::SharedPtr node_;
        std::shared_ptr<rclcpp::SingleThreadedExecutor> executor_;
        ComponentLoader loader_;
        std::map<std::string, Entry> components_;
        bool shut_down_{false};
    };

} // namespace astra::components

#endif // ASTRA_COMPONENTS_COMPONENT_CONTAINER_HPP_
