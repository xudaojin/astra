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
#ifndef ASTRA_COMPONENTS_COMPONENT_HPP_
#define ASTRA_COMPONENTS_COMPONENT_HPP_

/// Component: a Node wrapped in a lifecycle
/// (`docs/design/astra_components.md` §3.2).

#include <cstdint>
#include <memory>
#include <utility>

#include "astra/components/exceptions.hpp"
#include "astra/rclcpp/node.hpp"

namespace astra::components
{

    /// The four lifecycle states of a component (§3.2).
    enum class LifecycleState : std::uint8_t
    {
        kUnconfigured = 0,
        kInactive = 1,
        kActive = 2,
        kFinalized = 3,
    };

    /// Stable name of @p state ("kUnconfigured"), used in error messages and tests.
    const char* to_string(LifecycleState state) noexcept;

    /// A long-lived unit of work with an explicit lifecycle.
    ///
    /// A component is created by a ComponentFactory, which receives the Node the
    /// ComponentContainer injected. The component then acquires and releases its
    /// entities in the callbacks:
    ///
    /// erbatim
    /// kUnconfigured --configure()--> kInactive --activate()--> kActive
    ///       ^                            ^                          |
    ///       |                            +------deactivate()--------+
    ///       +--------cleanup()-----------+
    ///
    /// any non-finalized state --shutdown()--> kFinalized (terminal, idempotent)
    ///
    /// Contract of every transition:
    ///  - the public method validates the source state first and throws
    ///    ComponentError(kInvalidTransition) without calling the callback otherwise;
    ///  - the state changes only **after** the callback returned; a callback that
    ///    throws leaves the state as it was and surfaces as
    ///    ComponentError(kCallbackFailed), so a failed configure() leaves the
    ///    component kUnconfigured and a retry is legal;
    ///  - shutdown() is the exception on both counts: it is legal from every
    ///    non-finalized state, and calling it on a finalized component is a no-op
    ///    (the container calls it while tearing down components it did not finalize
    ///    itself).
    ///
    /// Thread safety: none. A component is owned by one container and its
    /// transitions run on the thread that calls them (§3.7).
    class Component : public std::enable_shared_from_this<Component>
    {
    public:
        using SharedPtr = std::shared_ptr<Component>;

        /// @p node is the container's node; it may be empty only for a component used
        /// outside a container in a unit test.
        explicit Component(rclcpp::Node::SharedPtr node);

        virtual ~Component();

        Component(const Component&) = delete;
        Component& operator=(const Component&) = delete;

        /// The node injected by the container; empty only when it was constructed with
        /// an empty pointer.
        rclcpp::Node::SharedPtr node() const { return node_; }

        LifecycleState state() const noexcept { return state_; }

        /// to_string(state()), for diagnostics.
        const char* state_name() const noexcept { return to_string(state_); }

        /// kUnconfigured -> kInactive. Throws ComponentError(kInvalidTransition) from
        /// any other state, ComponentError(kCallbackFailed) when on_configure() threw.
        void configure();

        /// kInactive -> kActive. Same error contract as configure().
        void activate();

        /// kActive -> kInactive. Same error contract as configure().
        void deactivate();

        /// kInactive -> kUnconfigured. Same error contract as configure().
        void cleanup();

        /// Any non-finalized state -> kFinalized, calling on_shutdown() once.
        ///
        /// Idempotent: calling it again does nothing. A throwing on_shutdown() leaves
        /// the state unchanged and throws ComponentError(kCallbackFailed).
        void shutdown();

    protected:
        /// Acquire everything the component needs while inactive.
        virtual void on_configure() = 0;
        /// Start work: create publishers/subscriptions/timers and publish.
        virtual void on_activate() = 0;
        /// Stop work but keep the configuration.
        virtual void on_deactivate() = 0;
        /// Release the configuration acquired in on_configure().
        virtual void on_cleanup() = 0;
        /// Final release; called exactly once by a successful shutdown().
        virtual void on_shutdown() = 0;

    private:
        friend class ComponentRegistry;

        /// The registry always overwrites the node it passes to the factory, so
        /// node() is the container's node even if a plugin ignored the argument.
        void attach_node(rclcpp::Node::SharedPtr node) noexcept { node_ = std::move(node); }

        using Transition = void (Component::*)();

        /// Validate @p expected, run @p callback, then move to @p next.
        void run_transition(LifecycleState expected, LifecycleState next, const char* operation, Transition callback);

        rclcpp::Node::SharedPtr node_;
        LifecycleState state_{LifecycleState::kUnconfigured};
    };

} // namespace astra::components

#endif // ASTRA_COMPONENTS_COMPONENT_HPP_
