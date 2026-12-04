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
#ifndef ASTRA_COMPONENTS_COMPONENT_REGISTRY_HPP_
#define ASTRA_COMPONENTS_COMPONENT_REGISTRY_HPP_

/// The process-wide component registry and the static-registration macro
/// (`docs/design/astra_components.md` §3.3).

#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "astra/components/component.hpp"

namespace astra::components
{

    /// name -> instance. The node argument is always the container's node, so a
    /// plugin constructs its component from the injection point instead of reaching
    /// for a global.
    using ComponentFactory = std::function<std::shared_ptr<Component>(rclcpp::Node::SharedPtr)>;

    /// The process-wide registry of component factories.
    ///
    /// A singleton by construction (`instance()` returns the one object living in
    /// libastra_components.so), because a plugin loaded with dlopen() and the
    /// program that loaded it must see the same table. astra_components is built
    /// SHARED for exactly this reason (docs/03 D12) and registered its own
    /// dependency on it.
    ///
    /// Thread safety: every method is safe to call from any thread. create() runs
    /// the factory outside the registry lock, so a factory that calls back into the
    /// registry cannot deadlock.
    class ComponentRegistry
    {
    public:
        using SharedPtr = std::shared_ptr<Component>;

        /// The process-wide registry.
        static ComponentRegistry& instance();

        ComponentRegistry(const ComponentRegistry&) = delete;
        ComponentRegistry& operator=(const ComponentRegistry&) = delete;

        /// Add @p factory under @p name.
        ///
        /// @throws ComponentError(kInvalidArgument) for an empty name or an empty
        ///   factory; ComponentError(kAlreadyRegistered) when the name is taken. The
        ///   existing entry is left untouched, so a rejected duplicate never replaces
        ///   a working factory.
        void register_component(const std::string& name, ComponentFactory factory);

        /// The no-throw form used by ASTRA_REGISTER_COMPONENT: a static initializer
        /// must not throw (dlopen() would terminate the process). Returns false for
        /// every rejection register_component() would throw for; inside a library load
        /// the duplicate is recorded and surfaces from ComponentLoader::load().
        bool try_register_component(const std::string& name, ComponentFactory factory);

        /// Run the factory of @p name with @p node and return the instance.
        ///
        /// The injected node always replaces whatever the component was constructed
        /// with. The returned pointer extends the life of the plugin library that
        /// registered the factory: the library is not unloaded until the last
        /// instance created from it is gone (§4.4), which is what makes
        /// "destroy instances, then dlclose" structural rather than a convention.
        ///
        /// @throws ComponentError(kInvalidArgument) for an empty name,
        ///   ComponentError(kNotFound) when the name is unknown or its library is no
        ///   longer loaded, ComponentError(kNullComponent) when the factory returned
        ///   null. Exceptions thrown by the factory itself propagate unchanged.
        std::shared_ptr<Component> create(const std::string& name, rclcpp::Node::SharedPtr node);

        /// Registered names, sorted (std::map order, so tests can compare exactly).
        std::vector<std::string> names() const;

        bool contains(const std::string& name) const;

        /// Number of registered names.
        std::size_t size() const;

        /// @name Loader-facing bookkeeping
        /// ComponentLoader owns the library lifetime; the registry only tags entries
        /// with the token of the library that registered them. These methods are not
        /// part of the component user API.
        ///@{

        /// Tie the registrations made under @p library to @p keepalive. While an
        /// instance created from such a registration is alive, the registry keeps the
        /// keepalive locked and the plugin therefore stays mapped.
        void set_library_keepalive(const std::string& library, std::shared_ptr<void> keepalive);

        /// Remove the registration of @p name when it belongs to @p library.
        ///
        /// Used by ComponentContainer::unload_component(): after a component was
        /// destroyed, Create() must report kNotFound instead of returning a new
        /// instance of it. A name registered by the program (no library token) is
        /// never removed by a container. Returns true when an entry was removed.
        bool unregister_component(const std::string& name, const std::string& library) noexcept;

        /// Remove every registration tagged @p library and its keepalive. Called
        /// immediately before dlclose(), so no std::function whose code lives in the
        /// plugin outlives it. Returns the number of removed registrations.
        std::size_t unregister_library(const std::string& library) noexcept;

        /// Registrations currently tagged @p library.
        std::size_t library_component_count(const std::string& library) const;

        /// Duplicate names rejected during the load of @p library, and clear them.
        std::vector<std::string> take_registration_failures(const std::string& library);

        ///@}

    private:
        struct Entry
        {
            ComponentFactory factory;
            std::string library;
        };

        ComponentRegistry() = default;

        /// Shared body of the two registration entry points. @p record_failure is
        /// true only for the no-throw form, which has no caller to report to.
        bool register_impl(const std::string& name, ComponentFactory factory, bool record_failure);

        mutable std::mutex mutex_;
        std::map<std::string, Entry> entries_;
        std::map<std::string, std::weak_ptr<void>> keepalives_;
        std::vector<std::pair<std::string, std::string>> registration_failures_;
    };

    /// The library token registrations are tagged with while this object is alive.
    ///
    /// ComponentLoader opens it around dlopen(): the plugin's static registrars run
    /// inside that call, so every registration they perform belongs to the library
    /// being loaded and can be removed again before it is unloaded. Scopes nest: the
    /// destructor restores the previous token.
    class ScopedRegistrationOwner
    {
    public:
        explicit ScopedRegistrationOwner(std::string library);
        ~ScopedRegistrationOwner();

        ScopedRegistrationOwner(const ScopedRegistrationOwner&) = delete;
        ScopedRegistrationOwner& operator=(const ScopedRegistrationOwner&) = delete;

    private:
        std::string previous_;
    };

    /// What ASTRA_REGISTER_COMPONENT instantiates at namespace scope.
    ///
    /// The constructor never throws, so it is safe during a shared library's static
    /// initialization.
    class ComponentRegistration
    {
    public:
        ComponentRegistration(const char* name, ComponentFactory factory);

        ComponentRegistration(const ComponentRegistration&) = delete;
        ComponentRegistration& operator=(const ComponentRegistration&) = delete;
    };

} // namespace astra::components

/// Register @p ComponentType under the literal name @p ComponentName when the
/// translation unit is loaded.
///
/// Usage, at namespace scope in the plugin source:
/// class Talker final : public astra::components::Component {
///  public:
///   explicit Talker(astra::rclcpp::Node::SharedPtr node) : Component(std::move(node)) {}
///   ...
/// };
///
/// ASTRA_REGISTER_COMPONENT(Talker, "my_package.talker")
///
/// The class must be constructible from a single rclcpp::Node::SharedPtr, which
/// is what Component::Component() takes. A duplicate name is rejected; the
/// plugin's load then fails with kRegistrationFailed instead of terminating at
/// dlopen() time.
#define ASTRA_COMPONENTS_DETAIL_JOIN(prefix, suffix) ASTRA_COMPONENTS_DETAIL_JOIN_IMPL(prefix, suffix)
#define ASTRA_COMPONENTS_DETAIL_JOIN_IMPL(prefix, suffix) prefix##suffix
#define ASTRA_REGISTER_COMPONENT(ComponentType, ComponentName)                                                         \
    namespace                                                                                                          \
    {                                                                                                                  \
        const ::astra::components::ComponentRegistration ASTRA_COMPONENTS_DETAIL_JOIN(astra_component_registration_,   \
                                                                                      __COUNTER__)(                    \
            ComponentName,                                                                                             \
            [](::astra::rclcpp::Node::SharedPtr node) -> std::shared_ptr<::astra::components::Component>               \
            { return std::make_shared<ComponentType>(std::move(node)); });                                             \
    } // namespace

#endif // ASTRA_COMPONENTS_COMPONENT_REGISTRY_HPP_
